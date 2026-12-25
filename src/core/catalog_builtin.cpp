// SPDX-License-Identifier: MIT
// The index the program carries: our own mods (the PT-BR translation and the stamina mod). Their files are built on the player's PC
// from the player's own game (nothing of the game is downloaded), and they should be there even before any catalog
// is configured or reachable.
#include "desmm/catalog.hpp"

namespace desmm {

const char* builtin_catalog_json() {
    return R"JSON({
  "schema": 1,
  "name": "Built in",
  "authors": ["StarKillerChief"],
  "mods": [
    {
      "id": "ptbr",
      "name": "Tradução PT-BR",
      "author": "StarKillerChief",
      "description": {
        "pt-BR": "O jogo inteiro em português do Brasil: menus, itens, diálogos, legendas, letreiros e telas de carregamento. Montada no seu PC a partir do seu próprio jogo.",
        "en": "The whole game in Brazilian Portuguese: menus, items, dialogue, subtitles, banners and loading screens. Built on your PC from your own game."
      },
      "category": "language",
      "homepage": "https://github.com/StarKillerChief/demons-souls-pt-br",
      "online": "look",
      "badge": { "pt-BR": "Opcional", "en": "Optional" },
      "source": {
        "kind": "generated",
        "generator": "ptbr",
        "repo": "StarKillerChief/demons-souls-pt-br",
        "asset": "PT-BR-Soulbrandt.zip"
      }
    },
    {
      "id": "unlimited-stamina-out-of-combat",
      "name": "Unlimited Stamina Out of Combat",
      "author": "StarKillerChief",
      "description": {
        "pt-BR": "Stamina Ilimitada Fora de Combate: correr não gasta stamina enquanto nenhum inimigo está lutando com você. Em luta e contra chefes, gasta o mesmo de sempre. Rolar, atacar e defender não mudam. Co-op não testado. Montado no seu PC a partir do seu próprio jogo (edição americana, BLUS30443).",
        "en": "Running costs no stamina while no enemy is fighting you. In fights and against bosses it costs what it always did. Rolling, attacking and blocking do not change. Co-op is not tested. Built on your PC from your own game (US edition, BLUS30443)."
      },
      "category": "gameplay",
      "homepage": "https://github.com/StarKillerChief/demons-souls-unlimited-stamina-out-of-combat",
      "online": "gameplay",
      "source": {
        "kind": "github",
        "repo": "StarKillerChief/demons-souls-unlimited-stamina-out-of-combat",
        "asset": "Unlimited-Stamina-Mod-Manager.zip"
      }
    }
  ]
})JSON";
}

}  // namespace desmm
