# 翡翠莲塘单缸与双屏素材

菜单第 1 项（场景 ID 0）使用 scene12s.bin（单缸）、scene12.bin（左屏）和 scene12r.bin（右屏）。在本目录用 C++17、pkg-config 和 libpng 运行以下命令。

```sh
out=$(mktemp -d)
c++ -O2 -std=c++17 pack_jade.cpp $(pkg-config --cflags --libs libpng) -o "$out/pack_jade"
"$out/pack_jade" "$out"
cmp "$out/scene12.bin" ../../firmware/codex_pet/aquarium/assets/aq_scene12.bin
cmp "$out/scene12r.bin" ../../firmware/codex_pet/aquarium/assets/aq_scene12r.bin
cmp "$out/scene12s.bin" ../../firmware/codex_pet/aquarium/assets/aq_scene12s.bin
```

水景取自 art/water.png，两岸石头、水草、枯叶和右下角的植物取自 art/banks.png。两者沿用前一版的图像和放置参数。只从首版全景 art/original.png 提取上方荷叶、叶柄和须根。旧版独立荷叶图 art/lotus.png 不再参与打包。

contours 按整株描出近景和中景，细根用局部透明度。三根中景叶柄末端用同一根叶柄的纹理延长到现有石头后面。岸边最后叠放。导出 lotus-front.png 和 lotus-mid.png 可单独看荷叶，banks.png 为原有岸边，water.png 为水景，panorama.png 为无鱼合成图。每层 2620 × 452，左右视口从 x=0 和 x=1340 开始，中间 60 像素为两屏间距。

单缸由 pack_solo 从同一水景裁取 1280 × 452 画面，分开放置左上大荷叶、右上小荷叶和两岸，保留中央水域。设备继续使用 AQSC v2 RGB565 画面和两档带透明边缘的遮挡数据。两张 TF 卡的 aquarium 目录均应保留无 aq_ 前缀的三份文件。更改荷叶轮廓后在 tests/aquarium_preview 中运行 check_jade_occlusion 和 check_solo_occlusion，复核叶片、叶柄、空水区和光束处的深度与触摸。
