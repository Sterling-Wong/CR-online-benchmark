# ONNX 选手模板

目录内提供示例模型 `policy.onnx`。运行 `python3 export.py` 可重新生成该模型。导出脚本需要开发环境安装 `onnx`，评测只加载 ONNX Runtime CPU。示例图读取形状为 `[1, 4]` 的 `float32` 输入 `costs`，输出同形状的 `scores`。示例选手按打分尝试合法手牌，并从位图中选择目标。提交前可替换模型及其观测适配代码，并更新 `meta.json` 中的模型来源与许可证。
