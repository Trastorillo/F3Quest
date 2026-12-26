# Figuras de origami

Plegadas y escaneadas por Trastorillo (https://sketchfab.com/trastorillo), licencia CC BY 4.0. Diseños de Jacky Chan, Wonseon Seo,
Roman Diaz, Robert Lang, Meng Weining, Kyohei Katsuta, Han Ji Woo, Eric Joisel, Ronald Koh, Shun Kato, Hojyo Takashi y Gen Hagiwara.

1. `blender -b --factory-startup -P aligera.py -- <salida> <escaneo.glb>...` (la carpeta de salida, con `low/` y `ver/` dentro)
2. `python empaqueta.py <salida>` (numpy y Pillow): escribe `android/assets/origami.pak`
