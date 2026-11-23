// SPDX-License-Identifier: MIT
// The index the program carries: only the PT-BR translation. It is ours, its files are built on the player's PC
// from the player's own game (nothing of the game is downloaded), and it should be there even before any catalog
// is configured or reachable.
#include "desmm/catalog.hpp"

namespace desmm {

const char* builtin_catalog_json() {
    return R"JSON({
  "schema": 1,
  "name": "Built in",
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
    }
  ]
})JSON";
}

}  // namespace desmm
