# ONNX 选手模板

目录内提供示例模型 `policy.onnx`。运行 `python3 export.py` 可重新生成该模型。导出脚本需要开发环境安装 `onnx`，评测只加载 ONNX Runtime CPU。示例图读取形状为 `[1, 4]` 的 `float32` 输入 `costs`，输出同形状的 `scores`。示例选手按打分尝试合法手牌，并从位图中选择目标。提交前可替换模型及其观测适配代码，并更新 `meta.json` 中的模型来源与许可证。

## 从公开观测拟合一个可投稿的模型

先按仓库 README 准备 CRForge、JDK 21 与 Python 3.12，在本地训练环境安装依赖。

```bash
python -m pip install -r engine/requirements.txt
python -m pip install -r requirements-bot.lock
python -m pip install onnx==1.18.0
python workspace/templates/onnx/train_example.py --workers 2 --output submissions/s1/alice__model
python workspace/check.py submissions/s1/alice__model --author alice --smoke
python workspace/challenge.py submissions/s1/alice__model --fast --workers 2
```

示例从两席的合法出牌中采样，以最低费用的可出手牌为监督标签，拟合四个手牌分数。导出后在相同输入上核对 ONNX Runtime 与 NumPy 输出。将自己的署名、模型来源及许可填入生成的 meta.json。

S2 可在同一包中添加 `deck-<排序后的八个基础卡ID，以连字符连接>.onnx`，每个权重接受与 policy.onnx 一致的输入和输出。BOT 读取本方公开卡组并选取对应权重，其余牌组使用 policy.onnx。

更多 `PublicEnv` / `VectorPublicEnv` 并行采样与 S2 自组阵容训练示例见 [本地工具链与实验参考](../../../docs/reference/TOOLS_AND_EVAL.md#四onnx-采样训练与导出接口)。
