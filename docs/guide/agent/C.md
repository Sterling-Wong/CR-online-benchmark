# C · 训练与导出 ONNX

请使用固定版本的 CRForge，以两席公开观测训练一个 CPU ONNX BOT。先运行环境自检，在作者环境安装训练示例使用的 ONNX 依赖。以 `python workspace/templates/onnx/train_example.py --workers 2 --output submissions/<赛季>/<登录名>__<标识>` 跑通并行采样、拟合、导出和数值核对。使用自己的算法迭代时记录数据、种子、损失与权重来源。S2 可按己方八张基础卡 ID 的排序选择同目录的专用模型。通过四局体检，用 challenge.py 做标准档评估，将 summary.md 和训练条件写入 PR，随后执行提示词 A。
