// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#include <igusado/igusa/io/textfileio.h>

#include "io/textcodec.h"

#include <QFile>
#include <QSaveFile>

#include <string>
#include <utility>

namespace igusado::igusa {

namespace {

TextIoResult deviceFailure(TextIoStatus status, const QFileDevice &file)
{
    TextIoResult result;
    result.status = status;
    result.message = file.errorString().toStdString();
    return result;
}

bool readAll(QFile &file, std::string &bytes)
{
    bytes.resize(static_cast<std::size_t>(file.size()));
    std::size_t used = 0;
    for (;;) {
        // サイズが分からない・読み込み中に増えたファイルにも対応する
        if (used == bytes.size())
            bytes.resize(used + 4096);
        const qint64 count = file.read(bytes.data() + used,
                                       static_cast<qint64>(bytes.size() - used));
        if (count < 0)
            return false;
        if (count == 0)
            break;
        used += static_cast<std::size_t>(count);
    }
    bytes.resize(used);
    return true;
}

} // namespace

TextFileIo::TextFileIo(QString path)
    : m_path(std::move(path))
{
}

TextIoResult TextFileIo::load(ITextBuffer &buffer, const TextLoadOptions &options)
{
    QFile file(m_path);
    if (!file.open(QIODevice::ReadOnly))
        return deviceFailure(TextIoStatus::OpenFailed, file);
    std::string bytes;
    if (!readAll(file, bytes))
        return deviceFailure(TextIoStatus::ReadFailed, file);

    return decodeText(std::move(bytes), options, buffer);
}

TextIoResult TextFileIo::save(const ITextReader &reader, const TextFormat &format)
{
    // 変換できないときは、ファイルに触る前に終える
    const bool utf8 = isUtf8Encoding(format.encoding);
    QByteArray encoded;
    if (!utf8) {
        const TextIoResult result = encodeText(reader, format, encoded);
        if (!result.ok())
            return result;
    }

    QSaveFile file(m_path);
    if (!file.open(QIODevice::WriteOnly))
        return deviceFailure(TextIoStatus::OpenFailed, file);
    bool ok = true;
    if (utf8) {
        if (format.bom)
            ok = file.write("\xEF\xBB\xBF", 3) == 3;
        if (ok) {
            reader.visit(0, reader.size(), [&](std::string_view chunk) {
                const auto size = static_cast<qint64>(chunk.size());
                ok = file.write(chunk.data(), size) == size;
                return ok;
            });
        }
    } else {
        ok = file.write(encoded) == encoded.size();
    }
    if (!ok || !file.commit())
        return deviceFailure(TextIoStatus::WriteFailed, file);
    return {};
}

} // namespace igusado::igusa
