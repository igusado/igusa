// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#pragma once

#include <QString>
#include <QStringConverter>

#include <string_view>

namespace igusado::igusa {

/// Converts UTF-8 to a QString. Unlike QString::fromUtf8(), it keeps a U+FEFF at the start.
inline QString toQString(std::string_view text)
{
    QStringDecoder decoder(QStringConverter::Utf8,
                           QStringConverter::Flag::Stateless
                               | QStringConverter::Flag::ConvertInitialBom);
    return decoder(QByteArrayView(text.data(), static_cast<qsizetype>(text.size())));
}

} // namespace igusado::igusa
