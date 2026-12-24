// La conexión con el servidor de salas (net/relay.h) en las gafas: la hace RelaySocket.java
#pragma once
#include <jni.h>

#include <memory>

#include "net/relay.h"

// env: el del hilo del juego, que es el único que la usa. nullptr: no se ha podido
std::unique_ptr<f3net::Pipe> makeRelayPipe(JNIEnv* env, jobject activity);
