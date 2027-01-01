// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#pragma once

#include <igusado/igusa/buffer/itextbuffer.h>
#include <igusado/igusa/common/textnavigation.h>

#include <QImage>
#include <QPalette>
#include <QRectF>
#include <QSizeF>

#include <memory>
#include <string_view>
#include <vector>

class QPainter;

namespace igusado::igusa {

/// The character that stands for an object in a line (U+FFFC).
inline constexpr std::string_view objectCharacter = "\xEF\xBF\xBC";
inline constexpr char32_t objectCodepoint = 0xFFFC;

/// The interface for objects shown inside a line of text. The same object can be placed at
/// several positions and stay in the undo history, so do not change it after creating it.
class IInlineObject
{
public:
    virtual ~IInlineObject() = default;

    virtual QSizeF size() const = 0;
    /// The height above the baseline of the text. By default the whole object stands on the
    /// baseline.
    virtual double ascent() const { return size().height(); }
    virtual void paint(QPainter &painter, const QRectF &rect, const QPalette &palette) const = 0;
};

using InlineObjectPtr = std::shared_ptr<const IInlineObject>;

/// An image.
class ImageObject final : public IInlineObject
{
public:
    /// Shown at the size of the image if size is empty.
    explicit ImageObject(QImage image, QSizeF size = {});

    QSizeF size() const override { return m_size; }
    void paint(QPainter &painter, const QRectF &rect, const QPalette &palette) const override;
    const QImage &image() const { return m_image; }

private:
    QImage m_image;
    QSizeF m_size;
};

struct PlacedObject
{
    TextOffset offset = 0; ///< The position of its objectCharacter
    InlineObjectPtr object;
};

using PlacedObjects = std::vector<PlacedObject>; ///< In order of position

/// @internal
/// Holds the positions of objects. They move with edits, and an object disappears with its
/// character.
class InlineObjects
{
public:
    void textChanged(const TextChange &change);
    PlacedObjects inRange(TextRange range) const;
    bool hasAny(TextRange range) const;
    const IInlineObject *at(TextOffset offset) const;
    const PlacedObjects &all() const { return m_objects; }

    /// Replaces the objects in a range.
    void replace(TextRange range, const PlacedObjects &objects);

private:
    PlacedObjects::const_iterator lowerBound(TextOffset offset) const;

    PlacedObjects m_objects;
};

} // namespace igusado::igusa
