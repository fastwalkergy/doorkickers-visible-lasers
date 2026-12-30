# era's Lights and Lasers (Light Blind)

Door Kickers 2 模组：**era's Lights and Lasers** 的 Light Blind 改版——在保留原版激光、战术灯和交战行为的基础上，让战术灯真正能够致盲敌人。

A Light Blind fork of **era's Lights and Lasers** for Door Kickers 2: keeps all the original visible/IR lasers, tactical lights and Engagement behavior, and makes tactical lights actually blind enemies.

---

## 中文

### 原版功能（全部保留）

- 可见激光、红外激光（随夜视切换）与战术灯
- 按枪械自定义激光/灯光位置、颜色、亮度、粗细、光点、光锥、光晕等
- 交战行为：瞄准或射击目标时自动开启激光/灯光，支持常亮与频闪
- 所有设置可在 Modloader 菜单中调整，也可在游戏中按 `Esc` 打开专属设置窗口

### Light Blind 新增内容

用战术灯照射敌人眼睛时，会施加原版闪光弹的眩晕效果：

- **常亮灯光**：每次暴露致盲一次；交战行为的 **频闪** 会在光束持续照眼时反复致盲
- **余光**：频闪灯光出现在敌人视野中但光束未命中眼睛时，造成部分致盲，每次闪光窗口内限定目标数量
- **距离衰减**：默认 2 米内满时长，灯光射程边缘剩 40%
- **多灯叠加**：同一目标被多个队友的灯同时有效照射时，每多一盏灯额外增加 50% 致盲时长（可调，0 = 关闭，最高 3 倍；只统计真正照到目标的灯）
- **背身惊动**：灯光照到背对的敌人时会惊动它，使其转身调查灯光来源（可关闭）
- **喊叫**：只在新暴露/新致盲时判定，正面默认 25%、背身惊动默认 45%，分别从两段、三段语音中随机且不连续重复；全局至少间隔 2.5 秒、同一敌人至少间隔 8 秒；敌人死亡时声音立即停止
- **队友致盲与护目镜**：默认只致盲敌人；开启队友致盲后，队友可佩戴护目镜，免疫余光且直射眼睛时长减半
- **逮捕目标投降**：HVT 等可逮捕目标被灯光致盲后会立即结束当前行动并进入已投降/可逮捕状态，可直接下达逮捕，不必近战；普通敌人每次新暴露有极小概率（默认 2%，可调，0 = 关闭）同样投降
- **音效**：灯光开关（快捷键/按钮）以及交战自动爆闪的开始与结束时播放开关提示音；持续频闪不重复播放

默认致盲时长 1.5 秒，将「灯光致盲 / Light blinds」设为 0 可关闭全部致盲效果。其余参数（余光比例、朝向角、眼睛命中半径、距离衰减、喊叫、背身惊动、多灯叠加加成、普通敌人致盲投降概率等）均可在 Modloader 设置中调整。

### 安装

1. 安装 Door Kickers 2 Modloader（dk2ml）：<https://github.com/gabrweu/doorkickers-modloader/releases>
2. 启用本模组后**完全退出游戏并重新启动**（模组菜单里的重启选项不会加载 DLL 模组）
3. 不要与原版 era's Lights and Lasers 同时启用，二者 Hook 同一段游戏代码

### 设置文件

本改版使用独立设置文件 `light_blind\settings.ini`（位于 Modloader 配置目录），不会覆盖原版的 `settings.ini`。首次运行时会复制原版设置，也可通过「复制原版模组的设置」按钮重新导入。

---

## English

### Original features (all kept)

- Visible lasers, IR lasers (switches with night vision) and tactical lights
- Per-gun laser/light position, color, brightness, beam thickness, dot, cone, lens glow, etc.
- Engagement behavior: automatically turn the laser/light on (steady or strobe) while aiming at or shooting a target
- All options configurable in the Modloader menu, plus an in-game settings window opened with `Esc`

### Light Blind additions

Shine a tactical light into an enemy's eyes and it applies the game's own flashbang stun:

- **Steady light**: dazzles once per exposure; the Engagement behavior's **Strobe** keeps re-dazzling while the beam stays on the eyes
- **Glance**: a strobing light seen in view without the beam on the eyes gives a share of the blind, limited to a few targets per flash window
- **Distance falloff**: full duration within 2 m, 40% left at the light's range edge by default
- **Multi-light stacking**: each additional trooper light actually dazzling the same target adds 50% blind time (adjustable, 0 = off, capped at 3x)
- **Back-lit alert**: a light covering an enemy's turned back alerts it and it turns to investigate the light (can be turned off)
- **Shout**: rolled only on a new exposure / new blind; 25% by default when dazzled and 45% when alerted by a light on the turned back, picked at random without immediate repeats from two blind cries / three shouts; global cooldown 2.5 s, 8 s per enemy; the voice stops as soon as the enemy dies
- **Teammates & goggles**: enemies only by default; when teammate blinding is enabled, teammates can wear goggles to ignore glances and take half the time from a direct eye hit
- **Arrest targets surrender**: an arrest target (HVT) dazzled by the light immediately drops its current actions and becomes surrendered / ready to arrest, so it can be arrested without melee; regular enemies have a small chance (2% by default, adjustable, 0 = off) to surrender on each new exposure
- **Sound**: a switch click plays when a light is turned on/off (hotkey/button) and when the automatic engagement strobe starts and stops; continuous strobing stays silent

Blinding lasts 1.5 s by default; set **Light blinds** to 0 to turn it off. Glance share, facing cone, eye-hit radius, distance falloff, shouts, back-lit alert, multi-light stacking bonus, regular-enemy surrender chance and more are all adjustable in the Modloader settings.

### Installation

1. Install the Door Kickers 2 Modloader (dk2ml): <https://github.com/gabrweu/doorkickers-modloader/releases>
2. After enabling the mod, quit the game completely and start it again (the restart option in the Mods menu does not load DLL mods)
3. Do not enable this together with the original era's Lights and Lasers: they hook the same game code

### Settings file

This fork keeps its own settings in `light_blind\settings.ini` inside the Modloader config folder, so it never overwrites the original mod's settings.ini. On first run it copies the original settings; the **Copy the original mod's settings** button re-imports them at any time.

---

## Credits

- Original mod and code: **era (gabrweu)** — <https://github.com/gabrweu/doorkickers-visible-lasers>
- Light Blind fork: **GYXS (孤影)** — <https://github.com/fastwalkergy/doorkickers-visible-lasers>