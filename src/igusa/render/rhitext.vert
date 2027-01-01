// SPDX-License-Identifier: MIT
// Copyright (c) 2026-2027 Igusado
#version 440

// 四角形の角 (0 か 1)
layout(location = 0) in vec2 corner;
// 四角形ごとの値。x・y・幅・高さの順。rect はピクセル、source はテクスチャの中の割合
layout(location = 1) in vec4 rect;
layout(location = 2) in vec4 source;
layout(location = 3) in vec4 color; // アルファを掛けた色

layout(location = 0) out vec2 texturePosition;
layout(location = 1) out vec4 textureColor;

layout(std140, binding = 0) uniform Block {
    mat4 matrix;
};

void main()
{
    texturePosition = source.xy + corner * source.zw;
    textureColor = color;
    gl_Position = matrix * vec4(rect.xy + corner * rect.zw, 0.0, 1.0);
}
