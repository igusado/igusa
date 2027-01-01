// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#include <igusado/igusa/io/mappedfileio.h>

#include "buffer/mappedfile.h"
#include "buffer/piecetree.h"
#include "common/utf8.h"
#include "io/textcodec.h"

#include <igusado/igusa/common/qtstring.h>

#include <QByteArray>
#include <QDir>
#include <QFileInfo>
#include <QRandomGenerator>
#include <QSaveFile>

#include <algorithm>
#include <atomic>
#include <thread>
#include <utility>
#include <vector>

namespace igusado::igusa {

namespace {

// UTF-8 の断片は変換しないので大きくてよい。元の文字コードの断片は、読むたびに変換するので小さくする
constexpr std::int64_t mappedPieceSize = 64 * 1024;
constexpr std::int64_t encodedPieceSize = 4 * 1024;
// 1つのスレッドがまとめて調べる大きさ
constexpr std::int64_t segmentSize = 16 * 1024 * 1024;
constexpr unsigned maxThreads = 8;

TextIoResult failure(TextIoStatus status, const QString &message = {})
{
    TextIoResult result;
    result.status = status;
    result.message = message.toStdString();
    return result;
}

// at 以前で最も近い、文字の境目。不正な UTF-8 では文字の途中のこともある
std::int64_t boundaryBefore(std::string_view text, std::int64_t at)
{
    for (int i = 0; i < 3 && at > 0 && at < static_cast<std::int64_t>(text.size())
         && utf8::isContinuation(text[static_cast<std::size_t>(at)]);
         ++i) {
        --at;
    }
    return at;
}

// 改行の種類ごとの数。隣り合う範囲は順に add() する
class BreakCounter
{
public:
    void add(std::string_view text)
    {
        if (text.empty())
            return;
        BreakCounter next;
        next.m_counts = PieceTree::countLineBreaks(text);
        next.m_empty = false;
        next.m_startsWithLf = text.front() == '\n';
        next.m_endsWithCr = text.back() == '\r';
        add(next);
    }
    void add(const BreakCounter &next)
    {
        if (next.m_empty)
            return;
        m_counts.lf += next.m_counts.lf;
        m_counts.cr += next.m_counts.cr;
        m_counts.crLf += next.m_counts.crLf + (m_endsWithCr && next.m_startsWithLf ? 1 : 0);
        if (m_empty)
            m_startsWithLf = next.m_startsWithLf;
        m_endsWithCr = next.m_endsWithCr;
        m_empty = false;
    }
    void store(TextIoResult &result) const
    {
        setLineEnding(m_counts.lf - m_counts.crLf, m_counts.crLf, m_counts.cr - m_counts.crLf,
                      result);
    }

private:
    PieceTree::BreakCounts m_counts;
    bool m_empty = true;
    bool m_startsWithLf = false;
    bool m_endsWithCr = false;
};

// 木の中身を取り出せる、一時的なバッファ
class TemporaryBuffer final : public PieceTextBuffer
{
public:
    EditResult assignEncoded(std::string bytes, const std::string &encoding,
                             std::string text) override
    {
        if (const ICharacterCodec *codec = characterCodec(encoding)) {
            if (auto built = buildTree(std::move(bytes), *codec, text)) {
                m_encoding = encoding;
                setTree(std::move(*built));
                return EditResult::Ok;
            }
        }
        return assign(std::move(text));
    }
    using PieceTextBuffer::tree;
    const std::string &encoding() const { return m_encoding; }

private:
    std::string m_encoding;
};

} // namespace

// ファイルの内容を調べて断片に分ける
class MappedFileLoad::Scanner
{
public:
    enum class Outcome { Done, Invalid, Cancelled };

    Scanner(std::shared_ptr<MappedFile> file, const CancelToken &cancel, const IoProgress &progress)
        : m_file(std::move(file))
        , m_cancel(cancel)
        , m_progress(progress)
    {
    }

    // 不正なバイトは、replaceInvalid なら U+FFFD に置き換え、そうでなければ Invalid を返す
    Outcome scanUtf8(std::int64_t skip, bool replaceInvalid)
    {
        const std::string_view all = m_file->bytes();
        const auto total = static_cast<std::int64_t>(all.size());
        const auto count = static_cast<std::size_t>((total - skip + segmentSize - 1) / segmentSize);
        std::vector<Segment> segments(count);
        std::atomic<std::size_t> next{0};
        std::atomic<std::int64_t> done{0};
        std::atomic<bool> invalid{false};
        const auto work = [&](bool reports) {
            for (std::size_t i; (i = next++) < count;) {
                const auto edge = [&](std::size_t index) {
                    const auto at = skip + static_cast<std::int64_t>(index) * segmentSize;
                    return index == 0 ? skip : at >= total ? total : boundaryBefore(all, at);
                };
                const std::int64_t begin = edge(i);
                const std::int64_t end = edge(i + 1);
                for (std::int64_t at = begin; at < end;) {
                    if (invalid || m_cancel.isCancelled())
                        return;
                    std::int64_t stop = std::min(at + mappedPieceSize, end);
                    if (stop < end)
                        stop = boundaryBefore(all, stop);
                    if (!addUtf8(segments[i], at, stop, replaceInvalid)) {
                        invalid = true;
                        return;
                    }
                    done += stop - at;
                    at = stop;
                }
                if (reports && m_progress)
                    m_progress(done, total);
            }
        };
        const unsigned threads
            = std::clamp(std::thread::hardware_concurrency() / 2, 1u, maxThreads);
        std::vector<std::thread> workers;
        for (unsigned i = 1; i < threads && i < count; ++i)
            workers.emplace_back(work, false);
        work(true);
        for (std::thread &worker : workers)
            worker.join();
        if (m_cancel.isCancelled())
            return Outcome::Cancelled;
        if (invalid)
            return Outcome::Invalid;
        for (Segment &segment : segments) {
            m_breaks.add(segment.breaks);
            m_replaced = m_replaced || segment.replaced;
            std::move(segment.pieces.begin(), segment.pieces.end(), std::back_inserter(m_pieces));
        }
        return Outcome::Done;
    }

    Outcome scanEncoded(std::int64_t skip, const ICharacterCodec &codec)
    {
        const std::string_view all = m_file->bytes();
        const auto total = static_cast<std::int64_t>(all.size());
        std::string text;
        std::int64_t reported = 0;
        int state = 0;
        for (std::int64_t at = skip; at < total;) {
            const int start = state;
            const auto length = static_cast<std::int64_t>(
                codec.decode(all.substr(static_cast<std::size_t>(at),
                                        static_cast<std::size_t>(encodedPieceSize) * 4),
                             static_cast<std::size_t>(encodedPieceSize), text, state));
            if (text.empty())
                return Outcome::Invalid;
            m_breaks.add(text);
            m_pieces.push_back(PieceTree::Piece::encoded(pointer(at), length, codec, text,
                                                          start, state));
            at += length;
            if (at - reported >= segmentSize) {
                reported = at;
                if (m_cancel.isCancelled())
                    return Outcome::Cancelled;
                if (m_progress)
                    m_progress(at, total);
            }
        }
        m_finalState = state;
        return Outcome::Done;
    }

    PieceTree build(TextIoResult &result)
    {
        m_breaks.store(result);
        result.replacedInvalid = m_replaced;
        PieceTree tree = PieceTreeEditor().build(std::move(m_pieces));
        tree.setFinalState(m_finalState);
        return tree;
    }

private:
    struct Segment
    {
        std::vector<PieceTree::Piece> pieces;
        BreakCounter breaks;
        bool replaced = false;
    };

    std::shared_ptr<const char> pointer(std::int64_t at) const
    {
        return {m_file, m_file->bytes().data() + at};
    }

    bool addUtf8(Segment &segment, std::int64_t begin, std::int64_t end, bool replaceInvalid) const
    {
        const std::string_view text = m_file->bytes().substr(static_cast<std::size_t>(begin),
                                                             static_cast<std::size_t>(end - begin));
        if (utf8::isValid(text)) {
            segment.breaks.add(text);
            segment.pieces.push_back(PieceTree::Piece::utf8(pointer(begin), end - begin));
            return true;
        }
        if (!replaceInvalid)
            return false;
        // 置き換えた断片だけをメモリに持つ
        const auto fixed = std::make_shared<const std::string>(toQString(text).toStdString());
        segment.breaks.add(*fixed);
        segment.replaced = true;
        segment.pieces.push_back(PieceTree::Piece::utf8(
            {fixed, fixed->data()}, static_cast<std::int64_t>(fixed->size())));
        return true;
    }

    std::shared_ptr<MappedFile> m_file;
    const CancelToken &m_cancel;
    const IoProgress &m_progress;
    std::vector<PieceTree::Piece> m_pieces;
    BreakCounter m_breaks;
    int m_finalState = 0;
    bool m_replaced = false;
};

struct MappedFileLoad::State
{
    std::shared_ptr<MappedFile> file;
    PieceTree tree;
    std::string encoding; // UTF-8 なら空
};

MappedFileLoad::MappedFileLoad(QString path, TextLoadOptions options)
    : m_path(std::move(path))
    , m_options(std::move(options))
    , m_state(std::make_unique<State>())
{
}

MappedFileLoad::~MappedFileLoad()
    = default;

TextIoResult MappedFileLoad::run(const CancelToken &cancel, const IoProgress &progress)
{
    QString error;
    m_state->file = MappedFile::open(m_path, error);
    if (!m_state->file)
        return failure(TextIoStatus::OpenFailed, error);
    const TextIoResult result = scan(cancel, progress);
    if (!result.ok())
        m_state->file.reset(); // 失敗したら、すぐにファイルを手放す
    return result;
}

TextIoResult MappedFileLoad::scan(const CancelToken &cancel, const IoProgress &progress)
{
    using Outcome = Scanner::Outcome;
    Scanner scanner(m_state->file, cancel, progress);
    std::optional<Outcome> outcome;
    // 判定のために UTF-8 として調べた結果は、そのまま使う
    const EncodingChoice choice = chooseEncoding(m_state->file->bytes(), m_options, [&] {
        outcome = scanner.scanUtf8(0, false);
        return *outcome != Outcome::Invalid;
    });
    TextIoResult result;
    result.format.encoding = choice.name;
    result.format.bom = choice.bomSize > 0;
    if (isUtf8Encoding(choice.name)) {
        if (outcome != Outcome::Done && outcome != Outcome::Cancelled)
            outcome = scanner.scanUtf8(choice.bomSize, m_options.replaceInvalid);
        if (outcome == Outcome::Invalid)
            return failure(TextIoStatus::DecodeFailed);
    } else {
        const ICharacterCodec *codec = characterCodec(choice.name);
        if (!codec)
            return loadIntoMemory();
        outcome = scanner.scanEncoded(choice.bomSize, *codec);
        // 不正なバイトのほか、codec の対応しない文字があるときもここに来る
        if (outcome == Outcome::Invalid)
            return loadIntoMemory();
        m_state->encoding = choice.name;
    }
    if (outcome == Outcome::Cancelled)
        return failure(TextIoStatus::Cancelled);
    m_state->tree = scanner.build(result);
    return result;
}

TextIoResult MappedFileLoad::loadIntoMemory()
{
    if (static_cast<std::int64_t>(m_state->file->bytes().size()) > memoryLimit)
        return failure(TextIoStatus::DecodeFailed);
    TemporaryBuffer buffer;
    TextIoResult result = decodeText(std::string(m_state->file->bytes()), m_options, buffer);
    m_state->tree = buffer.tree();
    m_state->encoding = buffer.encoding();
    m_state->file.reset();
    return result;
}

void MappedFileLoad::finish(MappedFileBuffer &buffer)
{
    buffer.m_file = std::move(m_state->file);
    buffer.setEncodedTree(std::exchange(m_state->tree, {}), m_state->encoding);
}

struct MappedFileSave::State
{
    PieceTree tree;
    std::shared_ptr<MappedFile> source;
    std::shared_ptr<MappedFile> saved;
    std::vector<EncodedWriter::Placement> places; // 断片ごとの、保存したファイルでの位置
};

MappedFileSave::MappedFileSave(MappedFileBuffer &buffer, QString path, TextFormat format)
    : m_buffer(buffer)
    , m_path(std::move(path))
    , m_format(std::move(format))
    , m_revision(buffer.revision())
    , m_snapshot(buffer.snapshot())
    , m_state(std::make_unique<State>())
{
    m_state->tree = buffer.tree();
    m_state->source = buffer.m_file;
}

MappedFileSave::~MappedFileSave()
    = default;

TextIoResult MappedFileSave::write(QSaveFile &out, const CancelToken &cancel,
                                   const IoProgress &progress)
{
    const bool utf8 = isUtf8Encoding(m_format.encoding);
    const auto put = [&out](const char *data, std::int64_t size) {
        return out.write(data, size) == size;
    };
    if (!utf8 && !characterCodec(m_format.encoding)) {
        // 状態を持つ文字コードなどは、まとめて変換する
        QByteArray bytes;
        const TextIoResult result = encodeText(*m_snapshot, m_format, bytes);
        if (!result.ok())
            return result;
        return put(bytes.constData(), bytes.size()) ? TextIoResult()
                                                    : failure(TextIoStatus::WriteFailed);
    }

    TextIoStatus status = TextIoStatus::Ok;
    std::int64_t written = 0;
    const auto append = [&](const char *data, std::int64_t size) {
        if (!put(data, size))
            status = TextIoStatus::WriteFailed;
        written += size;
    };
    if (m_format.bom) {
        const QByteArray bom = TextEncoder(m_format.encoding).bom();
        append(bom.constData(), bom.size());
    }
    const std::int64_t bomSize = written;
    EncodedWriter writer(
        m_format.encoding,
        [&append](std::string_view chunk) {
            append(chunk.data(), static_cast<std::int64_t>(chunk.size()));
        },
        true, static_cast<std::size_t>(mappedPieceSize));
    // 元のまま書き出した最後の断片の末尾が、後から省かれることがある
    std::size_t last = 0;
    const auto trimLast = [&](const EncodedWriter::Placement &place) {
        if (place.trimmed > 0) {
            m_state->places[last].trimmed = place.trimmed;
            m_state->places[last].trimmedState = place.trimmedState;
        }
    };
    std::string storage;
    std::int64_t done = 0;
    std::int64_t reported = 0;
    m_state->tree.visitPieces([&](const PieceTree::Piece &piece) {
        const bool verbatim = utf8 ? !piece.codec
                                   : piece.codec && piece.codec->name() == m_format.encoding;
        m_state->places.emplace_back();
        if (utf8) {
            const std::string_view text = piece.text(storage);
            if (verbatim)
                m_state->places.back().offset = written;
            append(text.data(), static_cast<std::int64_t>(text.size()));
        } else {
            EncodedWriter::Placement place = writer.add(
                {verbatim ? piece.stored() : piece.text(storage), verbatim, piece.startState,
                 piece.endState});
            trimLast(place);
            place.trimmed = 0;
            if (verbatim) {
                place.offset += bomSize;
                m_state->places.back() = place;
                last = m_state->places.size() - 1;
            }
            if (!writer.ok() && status == TextIoStatus::Ok)
                status = TextIoStatus::EncodeFailed;
        }
        done += piece.size;
        if (done - reported >= segmentSize) {
            reported = done;
            if (cancel.isCancelled())
                status = TextIoStatus::Cancelled;
            if (progress)
                progress(done, m_state->tree.size());
        }
        return status == TextIoStatus::Ok;
    });
    if (!utf8 && status == TextIoStatus::Ok) {
        if (m_state->tree.finalState() != 0)
            writer.add({{}, true, m_state->tree.finalState(), m_state->tree.finalState()});
        trimLast(writer.finish());
        if (!writer.ok() && status == TextIoStatus::Ok)
            status = TextIoStatus::EncodeFailed;
    }
    if (status == TextIoStatus::Ok && cancel.isCancelled())
        status = TextIoStatus::Cancelled;
    return failure(status, status == TextIoStatus::WriteFailed ? out.errorString() : QString());
}

TextIoResult MappedFileSave::run(const CancelToken &cancel, const IoProgress &progress)
{
    // シンボリックリンクは、リンク先を置き換える
    const QFileInfo info(m_path);
    const QString target = info.exists() ? info.canonicalFilePath() : m_path;
    QSaveFile out(target);
    if (!out.open(QIODevice::WriteOnly))
        return failure(TextIoStatus::OpenFailed, out.errorString());
    const TextIoResult result = write(out, cancel, progress);
    if (!result.ok())
        return result; // 書きかけのファイルは out が消す

    QString aside;
#ifdef _WIN32
    if (m_state->source && QFileInfo(target) == QFileInfo(m_state->source->path())) {
        aside = target
            + QStringLiteral(".old-%1")
                  .arg(QRandomGenerator::global()->generate(), 8, 16, QLatin1Char('0'));
        // QFile::rename() は、失敗するとコピーしようとするので使わない
        if (!QDir().rename(target, aside))
            return failure(TextIoStatus::WriteFailed);
    }
#endif
    if (!out.commit()) {
        const QString error = out.errorString();
        if (!aside.isEmpty())
            QDir().rename(aside, target);
        return failure(TextIoStatus::WriteFailed, error);
    }
    if (!aside.isEmpty())
        m_state->source->removeWhenClosed(aside);
    if (m_state->places.empty())
        return {};
    QString ignored; // 割り当てられなくても、保存はできている
    m_state->saved = MappedFile::open(target, ignored);
    return {};
}

void MappedFileSave::finish()
{
    if (m_state->saved && m_buffer.revision() == m_revision) {
        std::size_t index = 0;
        const auto move = [&](const PieceTree::Piece &piece) {
            PieceTree::Piece moved = piece;
            const EncodedWriter::Placement &place = m_state->places[index++];
            if (place.offset < 0)
                return moved;
            moved.data = {m_state->saved, m_state->saved->bytes().data() + place.offset};
            if (piece.codec) {
                moved.encodedSize -= static_cast<std::int64_t>(place.skipped + place.trimmed);
                moved.startState = place.startState;
                if (place.trimmed > 0)
                    moved.endState = place.trimmedState;
            }
            return moved;
        };
        m_buffer.relocate(PieceTreeEditor::transform(m_state->tree, move));
        m_buffer.m_file = m_state->saved;
    }
    // 古いファイルへの参照を手放す
    m_state->tree = {};
    m_snapshot.reset();
    m_state->source.reset();
    m_state->saved.reset();
}

} // namespace igusado::igusa
