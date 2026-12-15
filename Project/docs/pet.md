# AI 宠物形象（dsh-pet 流程记录）

我们计划给 AI 助手做一个专属宠物角色，制作流程参考
[PC2005-cloud/dsh-pet](https://github.com/PC2005-cloud/dsh-pet) 的
[MAKE-YOUR-OWN-PET.md](https://github.com/PC2005-cloud/dsh-pet/blob/main/MAKE-YOUR-OWN-PET.md)：
「AI 提示词 → 绿幕视频 → 抠像透明动画 → 宠物包」。

现在面板只做**静态形象 + 状态微动效**，等角色图片做好后上传即可替换默认的矢量小机器人。

## 形象怎么换

1. 打开后台 `#/plugin/@gagapony/ai-assistant`（AI 助手插件页），找到「宠物形象」。
2. 上传一张**透明底 PNG（或 JPG）**，后台会写到
   `plugins/@gagapony/ai-assistant/pet.png` 并把 `config.json` 的 `pet` 字段设为 `pet.png`。
3. 面板立即重建 AI 卡片：图片按比例完整显示在右侧卡片中间（`LV_IMAGE_ALIGN_CONTAIN`），
   并随语音状态微动：聆听上浮 / 思考下沉 / 回答上下弹跳（偏移量在
   `src/ui/core/ui_params.h` 的 `UI_AI_PET_IMG_*`）。
4. 不设置 `pet`（或删掉图片）时回退到代码画的矢量小机器人（`ai_pet.c`）。

> 建议图片：正方形或竖版，透明底，主体居中，长边 ≥ 512 px；深色卡片上效果最好。
> 后台把图片存进插件目录，重装插件会一起覆盖；备份请保留原图。

## dsh-pet 制作流程要点（后续做角色时照这个走）

1. **AI 提示词 → 源视频**：用可灵 / Runway / 豆包等生成 10 秒绿幕视频（背景纯绿 `#00FF00`，
   16:9，角色位置大小固定：头顶约 20%、脚底约 85%，首尾帧为标准正面站立；每个动作一段 mp4）。
2. **抠像 → 透明动画**：dsh-pet 的素材链脚本
   `watermark_step01.py → chroma_step02.py`（或 PR 手工抠像导出带 alpha 的 `.mov`）
   `→ normalize_step03.py → encode_thumbs_step04.py`，产出透明 webm。
3. **dsh-pet 插件化**：把透明素材放进插件包并在 `assets/config.jsonc` 配置动作
   （idle / 睡觉 / 点击等，睡觉是入睡-循环-醒来三段接力）。
4. **HomeCtl 适配（还没做，等角色定稿后再上）**：
   - 从透明动画里导出关键帧 PNG：`pet.png`（idle）、可选 `pet-listening.png`、
     `pet-thinking.png`、`pet-speaking.png`，面板按状态换图；
   - 或做 spritesheet + LVGL `lv_timer` 逐帧播放（更贴近 dsh-pet 的动画效果，但注意
     800×480 屏幕和毛玻璃软件渲染的开销，保持帧率克制）。
   - 需要动效时优先改 `src/ui/pages/ai/ai_pet.c` 的图片分支；
     动作/帧数参数继续放 `ui_params.h`。

## 参考链接

- 仓库：<https://github.com/PC2005-cloud/dsh-pet>
- 完整流程：<https://github.com/PC2005-cloud/dsh-pet/blob/main/MAKE-YOUR-OWN-PET.md>
