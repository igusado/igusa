// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#include <igusado/igusa/decoration/inlineobjects.h>

#include <QPainter>

#include <algorithm>
#include <utility>

namespace igusado::igusa {

ImageObject::ImageObject(QImage image, QSizeF size)
    : m_image(std::move(image))
    , m_size(size.isEmpty() ? m_image.deviceIndependentSize() : size)
{
}

void ImageObject::paint(QPainter &painter, const QRectF &rect, const QPalette &) const
{
    painter.save();
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    painter.drawImage(rect, m_image);
    painter.restore();
}

PlacedObjects::const_iterator InlineObjects::lowerBound(TextOffset offset) const
{
    return std::partition_point(m_objects.begin(), m_objects.end(),
                                [offset](const PlacedObject &o) { return o.offset < offset; });
}

void InlineObjects::textChanged(const TextChange &change)
{
    const auto first = lowerBound(change.offset);
    const auto last = lowerBound(change.offset + change.removedLength);
    auto it = m_objects.erase(first, last);
    for (; it != m_objects.end(); ++it)
        it->offset += change.insertedLength - change.removedLength;
}

PlacedObjects InlineObjects::inRange(TextRange range) const
{
    return PlacedObjects(lowerBound(range.start), lowerBound(range.end));
}

bool InlineObjects::hasAny(TextRange range) const
{
    const auto first = lowerBound(range.start);
    return first != m_objects.end() && first->offset < range.end;
}

const IInlineObject *InlineObjects::at(TextOffset offset) const
{
    const auto found = lowerBound(offset);
    return found != m_objects.end() && found->offset == offset ? found->object.get() : nullptr;
}

void InlineObjects::replace(TextRange range, const PlacedObjects &objects)
{
    const auto at = m_objects.erase(lowerBound(range.start), lowerBound(range.end));
    m_objects.insert(at, objects.begin(), objects.end());
}

} // namespace igusado::igusa
