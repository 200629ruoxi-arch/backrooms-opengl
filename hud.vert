#version 330 core
layout (location = 0) in vec2 aPos;      // 像素坐标，原点在窗口左下角
layout (location = 1) in vec4 aColor;

uniform vec2 viewport;                   // 窗口像素尺寸

out vec4 vColor;

void main()
{
    vec2 ndc = aPos / viewport * 2.0 - 1.0;
    gl_Position = vec4(ndc, 0.0, 1.0);
    vColor = aColor;
}
