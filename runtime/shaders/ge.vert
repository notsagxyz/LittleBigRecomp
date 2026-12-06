#version 450
// Los vértices llegan ya transformados por el frontend (CPU): solo se pasan al rasterizador.
layout(location = 0) in vec4 inPos;
layout(location = 1) in vec2 inUV;
layout(location = 2) in vec4 inCol;
layout(location = 3) in float inFog;
layout(location = 0) out vec2 vUV;
layout(location = 1) out vec4 vCol;
layout(location = 2) out float vFog;
void main() {
    gl_Position = inPos;
    gl_PointSize = 1.0;
    vUV = inUV;
    vCol = inCol;
    vFog = inFog;
}
