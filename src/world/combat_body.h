// Partes del cuerpo de personas y criaturas (BPTD del ESM): de qué hueso cuelga cada una, adónde apunta V.A.T.S.,
// la probabilidad de acertarle, cuánto daño recibe, si se corta o revienta y el muñón que queda.
// Las personas usan DefaultBodyPartData; las criaturas, el PNAM de su CREA.
// Formato del BPND (84 bytes) medido con "f3info record" sobre Fallout3.esm.
#pragma once
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "data/esm.h"

namespace f3 {

// Parte del cuerpo tal como la numeran los guiones (GetHitLocation, IsLimbGone)
enum GameLimb {
    kLimbTorso = 0, kLimbHead1 = 1, kLimbHead2 = 2, kLimbLeftArm1 = 3, kLimbLeftArm2 = 4, kLimbRightArm1 = 5,
    kLimbRightArm2 = 6, kLimbLeftLeg1 = 7, kLimbLeftLeg2 = 8, kLimbLeftLeg3 = 9, kLimbRightLeg1 = 10,
    kLimbRightLeg2 = 11, kLimbRightLeg3 = 12, kLimbBrain = 13, kLimbWeapon = 14, kLimbCount = 15
};

struct BodyPartDef {
    std::string name;        // BPTN ("Head", "Left Arm")
    std::string node;        // BPNN: hueso desde el que se corta
    std::string target;      // BPNT: adonde apunta V.A.T.S.
    std::string goreBone;    // NAM4: hueso del muñón
    std::string goreModel;   // NAM1: modelo del muñón ("Gore\\HeadBits01.NIF"), vacío si no hay
    float damageMult = 1;
    uint8_t flags = 0;       // 0x01 se corta, 0x08 revienta
    int limb = 0;            // GameLimb
    int healthPct = 100;     // salud de la parte (porcentaje de la del personaje)
    int toHit = 50;          // probabilidad base de acertarle en V.A.T.S.
    int explodeChance = 0;   // porcentaje
    uint32_t explodeDebris = 0, explodeExplosion = 0, severDebris = 0, severExplosion = 0;
    uint32_t severImpact = 0, explodeImpact = 0;
    float gorePos[3] = {0, 0, 0};  // de dónde sale el chorro, respecto al hueso
    bool severable() const { return (flags & 0x01) != 0; }
    bool explodable() const { return (flags & 0x08) != 0; }
};

struct BodyPartData {
    uint32_t formId = 0;
    std::string edid;
    std::vector<BodyPartDef> parts;
    const BodyPartDef* byLimb(int limb) const;
};

std::shared_ptr<const BodyPartData> readBodyParts(const EsmFile& esm, uint32_t bptd);
// GameLimb -> BodyPart de combat.h (tronco, cabeza, brazos, piernas) y al revés
int bodyPartOfLimb(int limb);
int limbOfBodyPart(int part);
const char* limbName(int limb);

}  // namespace f3
