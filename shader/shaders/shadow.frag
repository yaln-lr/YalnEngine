#version 450

// 阴影贴图是纯深度通道（无颜色附件）：片元着色器仅保留空入口以满足
// IYalnShaderProgram 的 Vertex+Fragment 图形程序组合规则，深度由光栅化写入。
void main() {
}
