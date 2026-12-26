# Figuras de origami

Plegadas y escaneadas por Trastorillo (https://sketchfab.com/trastorillo), licencia CC BY 4.0. Diseños de Jacky Chan, Wonseon Seo,
Roman Diaz, Robert Lang, Meng Weining, Kyohei Katsuta, Han Ji Woo, Eric Joisel, Ronald Koh, Shun Kato, Hojyo Takashi, Chuya Miyamoto y Gen Hagiwara. El de cada una está en `src/world/origami_names.inc` (falta el del grifo).

1. `blender -b --factory-startup -P aligera.py -- <salida> <escaneo.glb>...` (la carpeta de salida, con `low/` y `ver/` dentro)
2. `python empaqueta.py <salida>` (numpy y Pillow): escribe `android/assets/origami.pak`
