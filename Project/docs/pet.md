# AI 宠物形象（像素小禾 + dsh-pet 流程记录）

面板现在默认显示根据贴纸素材重绘的**像素风小禾**：从五格贴纸中分别取出角色、去掉
背景/站台/文字，统一成 64×64 像素网格和固定调色板，再用最近邻放大到 512×512 透明 PNG。
像素风在这个尺寸下更清楚，描边和表情细节的小误差也不会显得突兀。

![像素宠物状态：待机、眨眼、点我、聆听、思考、回答](pet-states.png)

上图从左到右：待机、眨眼、点我、聆听、思考、回答。

## 状态与图片（已实现）

| 状态 | 文件 | config 字段 | 画面 | 动效 |
|------|------|-------------|------|------|
| 待机 | `pet.png` | `pet` | 背包、扶带正面全身 | `AI_IDLE` 呼吸起伏 2px |
| 眨眼 | `pet-blink.png` | `pet_blink` | 和待机相同，闭眼线 | 待机时每 30 tick 闭眼 2 tick |
| 点我 | `pet-greet.png` | `pet_greet` | 竖大拇指 + 闪光 | 点击宠物后显示约 0.7s |
| 聆听 | `pet-listening.png` | `pet_listening` | 托腮大眼睛特写 | `AI_LISTENING` 上浮 6px + 轻晃 |
| 思考 | `pet-thinking.png` | `pet_thinking` | 笔记本电脑 + 桌面 | `AI_THINKING` 下沉 3px + 轻晃 |
| 回答 | `pet-speaking.png` | `pet_speaking` | 张开双臂、笑脸 | `AI_SPEAKING` 上下弹跳 5px |

五张来源贴纸上的「地铁上啦~ / 搬砖中 / 干饭去咯 / 想你啦 / 我下班啦」文字没有保留；
文字交给界面状态条和回答气泡，宠物本身只负责表情和姿态。点击宠物仍然只触发一次语音
唤醒，`点我` 是叠加在聆听状态上的短暂视觉反馈。

图片在 `plugins/@gagapony/ai-assistant/`。原有矢量小机器人仍然保留，作为没配待机图时的回退。

## 形象怎么换

1. 打开后台 `#/plugin/@gagapony/ai-assistant`（AI 助手插件页），找到「宠物形象」。
2. 先在下拉里选要替换的状态（待机 / 眨眼 / 点我 / 聆听 / 思考 / 回答），再选择一张
   PNG 或 JPG 上传。后台会写入插件目录对应的 `pet*.png`，并把文件名写进 `config.json`
   的对应字段（`pet`、`pet_blink`、`pet_greet`、`pet_listening`、`pet_thinking`、`pet_speaking`）。
3. 上传和保存都会置变更标志，主循环热重载插件并重建 AI 卡片，不需要重启。
4. 某个状态没有配图时回退到待机图；待机图也没有（或文件不存在）时回退到矢量小机器人。

推荐规格：

- 512×512 透明底 PNG，主体在 64×64 网格内留约 2 像素边距；
- 沿 64×64 网格画，最后用最近邻整数倍放大，不要抗锯齿；
- 颜色尽量少（当前素材约 23 色），加 1px 深棕描边会在深色玻璃卡片上更清晰；
- 用 PNG 保留透明通道；JPG 会带底色，只适合临时试验。

## 实现位置

- `src/ui/pages/ai/ai_pet.c`：一个 `lv_image` 对象按状态切换图片；待机呼吸、聆听/思考
  轻晃、回答弹跳、点击弹跳都是 `translate_y` 整数三角波；另外负责待机眨眼和点击反馈。
- `src/ui/pages/ai/ai_page.c`：点宠物时先调用 `ai_pet_greet()`，再走原来的语音唤醒；
  页面只订阅 AI 状态机。
- `src/ui/pages/ai/plugin_ai.c`：从 `config.json` 解析 `pet*` 路径，检查文件存在后传给页面。
- `src/ui/core/ui_params.h`：`UI_AI_PET_TICK_MS`、`UI_AI_PET_BLINK_TICKS`、
  `UI_AI_PET_IMG_*`、`UI_AI_PET_GREET_TICKS` 控制全部节奏和位移。
- 动效只改已有图片控件的位移，不在每帧重新解码图片；只有状态切换/眨眼时才换图。

## 当前限制

- 目前是「状态关键帧 + 位移微动效」，没有逐帧翻页动画；回答状态也没有口型同步。
- 眨眼只做了待机；聆听、思考、回答状态短暂，没有单独做眨眼帧。
- 图片由 LVGL 按卡片框 `CONTAIN` 缩放，像素边缘可能带一点平滑；若要绝对硬边，
  后续可以按 `pet_box` 的目标尺寸导出整数倍图，或在卡片里做最近邻预缩放。

## dsh-pet 制作流程要点（后续逐帧动画版）

1. **AI 提示词 → 源视频**：用可灵 / Runway / 豆包等生成 10 秒绿幕视频（背景纯绿 `#00FF00`，
   16:9，角色位置大小固定：头顶约 20%、脚底约 85%，首尾帧为标准正面站立；每个动作一段 mp4）。
2. **抠像 → 透明动画**：dsh-pet 的素材链脚本
   `watermark_step01.py → chroma_step02.py`（或 PR 手工抠像导出带 alpha 的 `.mov`）
   `→ normalize_step03.py → encode_thumbs_step04.py`，产出透明 webm。
3. **dsh-pet 插件化**：把透明素材放进插件包并在 `assets/config.jsonc` 配置动作
   （idle / 睡觉 / 点击等，睡觉是入睡-循环-醒来三段接力）。
4. **HomeCtl 适配**：
   - 静态版已经用这五张贴纸完成：状态 PNG + `lv_image` 换图 + 位移；
   - 动画版可以导出 spritesheet，用 `lv_timer` 逐帧播放，或把 dsh-pet 的 webm 预转成
     每个动作的关键帧组；动作名保持现在的 idle / blink / greet / listening / thinking /
     speaking，便于替换；
   - 动作帧数、帧率先放 `ui_params.h`，注意 800×480 屏幕和毛玻璃软件渲染的开销，保持帧率克制。

## 参考链接

- 仓库：<https://github.com/PC2005-cloud/dsh-pet>
- 完整流程：<https://github.com/PC2005-cloud/dsh-pet/blob/main/MAKE-YOUR-OWN-PET.md>
