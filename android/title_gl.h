// La parte de GPU del menú de inicio: junta las capas del fondo y el menú en una textura (con las mezclas del juego, en
// 8 bits y sin linealizar) y la pinta como un panel. Solo se rehace cuando algo cambia: con el menú quieto cuesta lo
// mismo que cualquier panel. En el PC la sustituye tools/title_gl_pc.cpp, con las mismas órdenes.
#pragma once
#include <cstdint>
#include <vector>

#include "data/dds.h"
#include "world/menu_slides.h"

class TitleGl {
public:
    bool ready() const { return w_ > 0; }
    void init(int w, int h);
    void release();
    // Textura nueva, o la de id con otro contenido. Devuelve su id (0: ninguna)
    unsigned texture(unsigned id, int w, int h, const uint8_t* rgba);
    void drop(unsigned& id);
    // Entre begin y end: sobre negro, las capas de atrás adelante y el menú (color ya multiplicado por su alfa)
    void begin();
    void layer(const f3::MenuSlides::Layer& l, unsigned tex);
    void menu(unsigned from, unsigned to, float mix);  // de un lienzo del menú a otro (from 0: ya puesto)
    void end();
    void draw(const float mvp[16]) const;

    const std::vector<uint8_t>& pixels() const { return pc_; }  // solo en el PC

private:
    int w_ = 0, h_ = 0;
    unsigned layerProg_ = 0, menuProg_ = 0, panelProg_ = 0, vao_ = 0, vbo_ = 0, quadVao_ = 0, quadVbo_ = 0, fbo_ = 0, tex_ = 0;
    int uMix_ = -1, uMvp_ = -1;
    std::vector<uint8_t> pc_;
};
