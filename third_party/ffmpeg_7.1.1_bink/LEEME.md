# FFmpeg (solo Bink) para F3Quest

Bibliotecas de [FFmpeg](https://ffmpeg.org) 7.1.1, **sin modificar**, compiladas con lo justo para los vídeos del
juego (`Data/Video/*.bik`): el demultiplexor `bink` y los decodificadores `bink`, `binkaudio_rdft` y `binkaudio_dct`.

- Licencia: **LGPL 2.1 o posterior** (`COPYING.LGPLv2.1`). Sin partes GPL ni de pago.
- Van como bibliotecas compartidas (`libavutil.so`, `libavcodec.so`, `libavformat.so`) dentro del APK, así que se
  pueden cambiar por otras compiladas por quien quiera.
- Código fuente: <https://ffmpeg.org/releases/ffmpeg-7.1.1.tar.xz>
  (SHA-256 `733984395e0dbbe5c046abda2dc49a5544e7e0e1e2366bba849222ae9e3a03b1`).
- Para compilarlas otra vez: descomprime ese archivo junto a `build-android.sh` y ejecútalo con `sh` (Git Bash vale)
  con el NDK 29.0.14206865 instalado (no deja dentro rutas de quien compila). Copia luego `out-arm64/lib/*.so` e `out-arm64/include` aquí.
