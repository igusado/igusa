// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#version 440

layout(location = 0) in vec2 texturePosition;
layout(location = 1) in vec4 textureColor;

layout(location = 0) out vec4 result;

layout(binding = 1) uniform sampler2D image;

void main()
{
    result = texture(image, texturePosition) * textureColor;
}
