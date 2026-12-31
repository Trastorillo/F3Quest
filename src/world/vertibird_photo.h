// Una foto del Vertibird para la pantalla de novedades, hecha al momento con el modelo y las texturas de la copia del jugador:
// el APK no puede llevar ninguna imagen del juego.
#pragma once
#include "data/dds.h"

namespace f3 {
class GameData;
// En vuelo, sobre un cielo de atardecer. Tarda unas décimas: en otro hilo. false: falta el modelo
bool vertibirdPhoto(const GameData& data, int width, int height, Image& out);
}  // namespace f3
