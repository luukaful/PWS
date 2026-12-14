#ifndef PWS_GAMEMANAGER_H
#define PWS_GAMEMANAGER_H

#include "Game.h"

namespace pws {

    class GameManager {
    public:
        // Naam en game worden niet gekopieerd en moeten beschikbaar blijven.
        bool voegGameToe(const char* naam, Game& game);

        void begin();
        void update(float deltaTijd, const InputSystem& input, Scherm& scherm);
        bool moetRenderen() const { return beeldGewijzigd; }
        void render(Scherm& scherm);

    private:
        static constexpr uint8_t MAX_GAMES = 5;

        struct GameEntry {
            const char* naam = nullptr;
            Game* game = nullptr;
        };

        GameEntry games[MAX_GAMES] = {};

        uint8_t aantalGames = 0;
        uint8_t geselecteerdeGame = 0;

        // nullptr betekent dat het menu actief is.
        Game* actieveGame = nullptr;
        bool beeldGewijzigd = true;

        void updateMenu(const InputSystem& input, Scherm& scherm);
        void tekenMenu(Scherm& scherm);
    };

} // namespace pws

#endif // PWS_GAMEMANAGER_H
