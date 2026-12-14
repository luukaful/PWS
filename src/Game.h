#ifndef PWS_GAME_H
#define PWS_GAME_H

#include "AudioSystem.h"
#include "InputSystem.h"
#include "Scherm.h"

namespace pws {

    class Game {
    public:
        virtual ~Game() = default;

        // Reset de speltoestand bij elke start. Tekenen gebeurt alleen in render().
        virtual void begin(Scherm& scherm) = 0;

        // deltaTijd in seconden sinds de vorige update. Geef true terug als het beeld verandert.
        virtual bool update(float deltaTijd, const InputSystem& input) = 0;

        // Teken bij een wijziging het volledige spelbeeld met raylib.
        virtual void render(Scherm& scherm) = 0;
    };

} // namespace pws

#endif // PWS_GAME_H
