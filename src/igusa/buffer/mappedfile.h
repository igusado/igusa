// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
// Internal header: not part of the public API. It may change without notice.
#pragma once

#include <QDateTime>
#include <QFile>
#include <QString>
#include <QStringList>

#include <cstdint>
#include <memory>
#include <string_view>

namespace igusado::igusa {

// 読み取り専用でメモリに割り当てたファイル (memory mapped file)。
//
// 使っている間に他のプログラムがファイルを切り詰めたり、ディスクが外れたりすると、
// 読み取りの時点でプログラムが異常終了することがある。Windows では、できる限り
// 他のプログラムからの書き込みを禁止して防ぐ
class MappedFile
{
public:
    // 失敗すると nullptr を返し、error に理由を入れる
    static std::shared_ptr<MappedFile> open(const QString &path, QString &error);
    ~MappedFile();
    MappedFile(const MappedFile &) = delete;
    MappedFile &operator=(const MappedFile &) = delete;

    std::string_view bytes() const { return m_bytes; }
    const QString &path() const { return m_path; }
    // 開いた後に、ファイルの大きさか更新日時が変わったかどうか
    bool isChanged() const;

    // 使い終わったら path のファイルを消す (別名に退避した、置き換え前のファイル用)。
    // 参照が続いている間に何度も保存すると、複数になる
    void removeWhenClosed(const QString &path) { m_removePaths.append(path); }

private:
    explicit MappedFile(const QString &path);

    QFile m_file;
    QString m_path;
    QDateTime m_modified;
    std::string_view m_bytes;
    uchar *m_map = nullptr;
    QStringList m_removePaths;
#ifdef _WIN32
    void *m_lock = nullptr; // 書き込みを禁止するためのハンドル
#endif
};

} // namespace igusado::igusa
