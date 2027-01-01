// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#include "io/textcodec.h"

#include "common/utf8.h"

#include <igusado/igusa/common/qtstring.h>

#include <QString>
#include <QStringConverter>

#include <algorithm>
#include <limits>
#include <optional>
#include <utility>

namespace igusado::igusa {

namespace {

using Encoding = QStringConverter::Encoding;

std::optional<Encoding> unicodeEncoding(const std::string &name)
{
    const auto encoding = QStringConverter::encodingForName(QAnyStringView(name.c_str()));
    if (!encoding || *encoding == Encoding::Latin1 || *encoding == Encoding::System)
        return std::nullopt;
    return encoding;
}

int unitSize(Encoding encoding)
{
    switch (encoding) {
    case Encoding::Utf16:
    case Encoding::Utf16LE:
    case Encoding::Utf16BE:
        return 2;
    case Encoding::Utf32:
    case Encoding::Utf32LE:
    case Encoding::Utf32BE:
        return 4;
    default:
        return 1;
    }
}

qsizetype bomSize(Encoding encoding)
{
    return encoding == Encoding::Utf8 ? 3 : unitSize(encoding);
}

TextIoResult failure(TextIoStatus status)
{
    TextIoResult result;
    result.status = status;
    return result;
}

void detectLineEnding(const std::string &text, TextIoResult &result)
{
    std::int64_t lf = 0;
    std::int64_t crLf = 0;
    std::int64_t cr = 0;
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '\n') {
            ++lf;
        } else if (text[i] == '\r') {
            if (i + 1 < text.size() && text[i + 1] == '\n') {
                ++crLf;
                ++i;
            } else {
                ++cr;
            }
        }
    }
    setLineEnding(lf, crLf, cr, result);
}

} // namespace

void setLineEnding(std::int64_t lf, std::int64_t crLf, std::int64_t cr, TextIoResult &result)
{
    result.mixedLineEndings = (lf > 0) + (crLf > 0) + (cr > 0) > 1;
    if (lf + crLf + cr == 0)
        result.format.lineEnding = nativeLineEnding();
    else if (crLf >= lf && crLf >= cr)
        result.format.lineEnding = LineEnding::CrLf;
    else
        result.format.lineEnding = lf >= cr ? LineEnding::Lf : LineEnding::Cr;
}

std::string_view lineEndingText(LineEnding ending)
{
    switch (ending) {
    case LineEnding::CrLf:
        return "\r\n";
    case LineEnding::Cr:
        return "\r";
    case LineEnding::Lf:
        break;
    }
    return "\n";
}

std::string convertLineBreaks(std::string_view text, LineEnding ending)
{
    std::string result;
    result.reserve(text.size());
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] != '\r' && text[i] != '\n') {
            result += text[i];
            continue;
        }
        if (text[i] == '\r' && i + 1 < text.size() && text[i + 1] == '\n')
            ++i;
        result += lineEndingText(ending);
    }
    return result;
}

LineEnding nativeLineEnding()
{
#ifdef _WIN32
    return LineEnding::CrLf;
#else
    return LineEnding::Lf;
#endif
}

bool isUtf8Encoding(const std::string &encoding)
{
    return unicodeEncoding(encoding) == Encoding::Utf8;
}

EncodingChoice chooseEncoding(std::string_view bytes, const TextLoadOptions &options,
                              const std::function<bool()> &isValidUtf8)
{
    const auto headSize = static_cast<qsizetype>(std::min<std::size_t>(bytes.size(), 4));
    const std::optional<Encoding> detected
        = QStringConverter::encodingForData(QByteArrayView(bytes.data(), headSize));
    std::string name = options.encoding;
    if (name.empty()) {
        if (detected)
            name = QStringConverter::nameForEncoding(*detected);
        else if (options.fallbackEncoding.empty() || isValidUtf8())
            name = "UTF-8";
        else
            name = options.fallbackEncoding;
    }
    std::optional<Encoding> unicode = unicodeEncoding(name);
    if (!unicode || !detected)
        return {name, 0};
    // "UTF-16" のようにバイト順の指定がないときは BOM に従う
    if ((*unicode == Encoding::Utf16 && unitSize(*detected) == 2)
        || (*unicode == Encoding::Utf32 && unitSize(*detected) == 4)) {
        unicode = detected;
        name = QStringConverter::nameForEncoding(*detected);
    }
    return {name, *unicode == *detected ? bomSize(*detected) : 0};
}

TextIoResult decodeText(std::string bytes, const TextLoadOptions &options, ITextBuffer &buffer)
{
    const EncodingChoice choice
        = chooseEncoding(bytes, options, [&bytes] { return utf8::isValid(bytes); });
    const std::string &name = choice.name;
    const std::optional<Encoding> unicode = unicodeEncoding(name);
    const QByteArrayView all(bytes.data(), static_cast<qsizetype>(bytes.size()));
    const auto skip = static_cast<qsizetype>(choice.bomSize);
    TextIoResult result;
    result.format.encoding = name;
    result.format.bom = skip > 0;

    std::string text;
    if (unicode == Encoding::Utf8) {
        bytes.erase(0, static_cast<std::size_t>(skip));
        text = std::move(bytes);
        if (!utf8::isValid(text)) {
            if (!options.replaceInvalid)
                return failure(TextIoStatus::DecodeFailed);
            text = toQString(text).toStdString();
            result.replacedInvalid = true;
        }
    } else {
        CharsetDecoder decoder(name);
        if (!decoder.isValid())
            return failure(TextIoStatus::UnsupportedEncoding);
        const QByteArrayView body = all.sliced(skip);
        const QString decoded = decoder.decode(body, options.replaceInvalid);
        bool invalid = decoder.hasError() || !decoded.isValidUtf16()
            || (unicode && body.size() % unitSize(*unicode) != 0);
        if (!invalid && !unicode && decoded.contains(QChar::ReplacementCharacter)) {
            // 変換器がエラーを報告せずに置き換えた場合も見逃さない
            CharsetEncoder encoder(name);
            const QByteArray again = encoder.encode(decoded);
            invalid = again != body;
        }
        if (invalid && !options.replaceInvalid)
            return failure(TextIoStatus::DecodeFailed);
        result.replacedInvalid = invalid;
        text = decoded.toStdString();
        bytes.erase(0, static_cast<std::size_t>(skip));
    }

    detectLineEnding(text, result);
    const bool keepsBytes = unicode != Encoding::Utf8 && !result.replacedInvalid;
    const EditResult assigned = keepsBytes
        ? buffer.assignEncoded(std::move(bytes), result.format.encoding, std::move(text))
        : buffer.assign(std::move(text));
    if (assigned != EditResult::Ok)
        result.status = TextIoStatus::DecodeFailed;
    return result;
}

TextIoResult encodeText(const ITextReader &reader, const TextFormat &format, QByteArray &bytes)
{
    CharsetEncoder encoder(format.encoding);
    CharsetDecoder decoder(format.encoding);
    if (!encoder.isValid() || !decoder.isValid())
        return failure(TextIoStatus::UnsupportedEncoding);

    QString source; // 全体のテキスト
    bytes.clear();
    if (format.bom && unicodeEncoding(format.encoding)) {
        source = QChar(QChar::ByteOrderMark);
        bytes = encoder.encode(source);
    }
    // characterCodec() が対応しない文字コードは分けて変換できないので、全体をまとめる
    EncodedWriter writer(
        format.encoding,
        [&bytes](std::string_view chunk) {
            bytes.append(chunk.data(), static_cast<qsizetype>(chunk.size()));
        },
        false, std::numeric_limits<std::size_t>::max());
    reader.visitEncoded(0, reader.size(), format.encoding,
                        [&writer](const EncodedChunk &chunk) { writer.add(chunk); });
    writer.finish();
    source += toQString(reader.text());
    // 変換器は表せない文字を '?' などに置き換えることがあるので、元に戻して確かめる
    const QString restored = decoder.decode(bytes);
    if (!writer.ok() || restored != source)
        return failure(TextIoStatus::EncodeFailed);
    return {};
}

TextEncoder::TextEncoder(const std::string &encoding)
    : m_encoder(encoding)
    , m_decoder(encoding)
    , m_unicode(unicodeEncoding(encoding).has_value())
    , m_codec(characterCodec(encoding))
{
}

QByteArray TextEncoder::bom()
{
    if (!m_unicode)
        return {};
    return m_encoder.encode(QString(QChar(QChar::ByteOrderMark)));
}

QByteArray TextEncoder::convert(std::string_view text)
{
    // 状態を持つ文字コードの変換器は、Stateless でも前回の終わりの状態を引き継ぐ
    m_encoder.resetState();
    return m_encoder.encode(toQString(text));
}

bool TextEncoder::encode(std::string_view text, QByteArray &bytes)
{
    const QString source = toQString(text);
    m_encoder.resetState();
    m_decoder.resetState();
    bytes = m_encoder.encode(source);
    const QString restored = m_decoder.decode(bytes);
    return !m_encoder.hasError() && restored == source;
}

bool TextEncoder::encode(std::string_view text, EncodedPart &part, bool verifies)
{
    part = {};
    QByteArray bytes;
    bool ok = true;
    if (verifies)
        ok = encode(text, bytes);
    else
        bytes = convert(text);
    part.bytes = bytes.toStdString();
    if (!ok || !m_codec || !m_codec->isStateful())
        return ok;

    // JIS X 0201 のローマ字は ASCII とほとんど同じなので、変換器は、その後の英数字も
    // 切り替えずに出す。前にある文字で結果が変わらないように、ASCII の部分を分けて変換する
    const auto isAscii = [](char c) { return static_cast<unsigned char>(c) < 0x80; };
    if (part.bytes.find("\x1B(J") != std::string::npos
        && std::any_of(text.begin(), text.end(), isAscii)
        && !std::all_of(text.begin(), text.end(), isAscii)) {
        EncodedPart joined;
        for (std::size_t at = 0; at < text.size();) {
            const bool ascii = isAscii(text[at]);
            std::size_t end = at + 1;
            while (end < text.size() && isAscii(text[end]) == ascii)
                ++end;
            EncodedPart run;
            ok = encode(text.substr(at, end - at), run, verifies) && ok;
            if (at == 0)
                joined.startState = run.startState;
            else if (joined.endState != run.startState)
                joined.bytes += m_codec->escape(run.startState);
            joined.bytes += run.bytes;
            joined.endState = run.endState;
            at = end;
        }
        part = std::move(joined);
        return ok;
    }

    std::size_t head = 0;
    while (const std::size_t length
           = m_codec->escapeAt(std::string_view(part.bytes).substr(head), part.startState)) {
        head += length;
    }
    part.bytes.erase(0, head);
    const std::size_t escape = part.bytes.rfind('\x1B');
    int state = 0;
    if (escape != std::string::npos
        && escape + m_codec->escapeAt(std::string_view(part.bytes).substr(escape), state)
            == part.bytes.size()) {
        part.bytes.erase(escape);
    }
    std::string decoded;
    part.endState = part.startState;
    m_codec->decode(part.bytes, part.bytes.size() * 3, decoded, part.endState);
    return ok;
}

EncodedWriter::EncodedWriter(const std::string &encoding, Sink sink, bool verifies,
                             std::size_t limit)
    : m_codec(characterCodec(encoding))
    , m_encoding(encoding)
    , m_sink(std::move(sink))
    , m_verifies(verifies)
    , m_limit(limit)
{
}

EncodedWriter::Placement EncodedWriter::add(const EncodedChunk &chunk)
{
    Placement placement;
    if (!chunk.encoded) {
        m_pending += chunk.data;
        if (m_pending.size() >= m_limit)
            convertPending();
    } else if (chunk.data.empty()) {
        m_finalState = chunk.startState;
    } else {
        convertPending();
        put(chunk, placement);
    }
    placement.trimmed = std::exchange(m_trimmed, 0);
    placement.trimmedState = m_trimmedState;
    return placement;
}

void EncodedWriter::convertPending()
{
    if (m_pending.empty())
        return;
    if (!m_encoder)
        m_encoder = std::make_unique<TextEncoder>(m_encoding);
    // 状態を持つ文字コードでは、前後と状態が合えばエスケープシーケンスは要らない
    EncodedPart part;
    m_ok = m_encoder->encode(m_pending, part, m_verifies) && m_ok;
    m_pending.clear();
    Placement ignored;
    if (!part.bytes.empty())
        put({part.bytes, true, part.startState, part.endState}, ignored);
}

void EncodedWriter::put(EncodedChunk chunk, Placement &placement)
{
    if (!m_codec || !m_codec->isStateful()) {
        placement.offset = m_written;
        write(chunk.data);
        return;
    }
    int state = chunk.startState;
    const auto headLength = [&] {
        std::size_t head = 0;
        while (const std::size_t length = m_codec->escapeAt(chunk.data.substr(head), state))
            head += length;
        return head;
    };
    if (m_state == chunk.startState && (m_tail.empty() || headLength() == 0)) {
        writeTail();
        state = chunk.startState;
    } else {
        // 続いていなかった断片。エスケープシーケンスが並ぶと不正になるので、両側のものを省いて、
        // 必要なものを1つだけ入れる
        state = chunk.startState;
        placement.skipped = headLength();
        chunk.data.remove_prefix(placement.skipped);
        switchTo(state);
    }
    placement.startState = state;
    placement.offset = m_written;
    // 末尾のエスケープシーケンスは、次の断片が決まるまで待つ
    std::size_t end = chunk.data.size();
    for (;;) {
        const std::size_t at = chunk.data.substr(0, end).rfind('\x1B');
        if (at == std::string_view::npos)
            break;
        int ignored = 0;
        if (at + m_codec->escapeAt(chunk.data.substr(at, end - at), ignored) != end)
            break;
        end = at;
    }
    write(chunk.data.substr(0, end));
    if (end < chunk.data.size()) {
        std::string text;
        m_codec->decode(chunk.data.substr(0, end), end * 3, text, state);
        m_stateBeforeTail = state;
        m_tail = chunk.data.substr(end);
    }
    m_state = chunk.endState;
}

void EncodedWriter::write(std::string_view bytes)
{
    if (bytes.empty())
        return;
    m_sink(bytes);
    m_written += static_cast<std::int64_t>(bytes.size());
}

void EncodedWriter::writeTail()
{
    write(m_tail);
    m_tail.clear();
}

void EncodedWriter::switchTo(int state)
{
    if (!m_tail.empty()) {
        m_trimmed = m_tail.size();
        m_trimmedState = m_stateBeforeTail;
        m_state = m_stateBeforeTail;
        m_tail.clear();
    }
    if (m_state != state)
        write(m_codec->escape(state));
    m_state = state;
}

bool EncodedWriter::flush()
{
    convertPending();
    writeTail();
    return m_ok;
}

EncodedWriter::Placement EncodedWriter::finish()
{
    convertPending();
    // 元のファイルが 0 でない状態で終わっていたなら、そのままにする
    if (m_state != 0 && m_state != m_finalState)
        switchTo(0);
    writeTail();
    Placement placement;
    placement.trimmed = std::exchange(m_trimmed, 0);
    placement.trimmedState = m_trimmedState;
    return placement;
}

} // namespace igusado::igusa
