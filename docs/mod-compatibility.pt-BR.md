[English](mod-compatibility.md) | **Português (Brasil)**

# Mods de Demon's Souls no Soulbrandt: lista de compatibilidade

Os 151 mods que estavam na [página de Demon's Souls no Nexus Mods](https://www.nexusmods.com/demonssouls) em 23/12/2026, separados por chance de funcionar no [Soulbrandt](https://github.com/JonathanDC64/Soulbrandt), o port nativo para PC.

> [!IMPORTANT]
> **Quase tudo aqui vem da leitura da página de cada mod, não de jogar.** Carregamos só 2 dos 151 mods no jogo e olhamos os arquivos de outros 6. "Deve funcionar" é uma estimativa, feita a partir das [regras de mods do Soulbrandt](soulbrandt-contract.md) e do que a página diz que o mod muda. Não é garantia.

**Achou um erro ou testou um mod?** [Avise aqui](https://github.com/StarKillerChief/demons-souls-mod-manager/issues/new?title=Compatibilidade%20de%20mod%3A%20). Autores de mods são muito bem-vindos. Diga o nome do mod, a sua versão do Soulbrandt e o que aconteceu.

## Resumo

| Resultado | Mods | O que quer dizer |
|---|--:|---|
| [Deve funcionar](#deve-funcionar) | 107 | Troca arquivos do jogo, que é o que o Soulbrandt carrega |
| [Precisa de um passo a mais](#precisa-de-um-passo-a-mais) | 5 | Deve dar para usar, mas não só instalando. A observação diz o que fazer |
| [Ainda não](#ainda-não) | 6 | Não funciona do jeito que vem. Teria que ser adaptado antes |
| [Feito para outra versão do jogo](#feito-para-outra-versão-do-jogo) | 8 | Pode não funcionar na versão americana (BLUS30443), que é a versão para a qual o gerenciador foi feito |
| [Não se sabe](#não-se-sabe) | 4 | A página não traz o suficiente para dizer |
| [Não é mod para o Soulbrandt](#não-é-mod-para-o-soulbrandt) | 21 | Ferramentas, saves, presets do ReShade, tabelas de trapaça e mods para o remake de PS5 |

## Jogar online com mods

**Todo mod que funciona no Soulbrandt também pode ser usado online com amigos, no Seamless co-op.** A condição é que todos na partida usem os mesmos mods.

| Jeito de jogar | Mods que só mudam visual, som ou texto | Mods que mudam o gameplay |
|---|---|---|
| **Seamless co-op**, com os seus amigos | Sim | **Sim, se todos tiverem os mesmos** |
| **Servidor padrão**, com todo mundo do servidor | Sim | Não. O Soulbrandt desliga o servidor padrão enquanto houver um ligado |

**O jeito fácil de ficar igual: uma coleção.** No Mod Manager, abra **Coleções** e copie o seu código. Seus amigos colam no Mod Manager deles, que pega os mesmos mods, nas mesmas versões de arquivo, e deixa tudo na mesma ordem de carregamento.

- **Contas Premium do Nexus** baixam tudo de uma vez. **Contas gratuitas** confirmam cada download no site do Nexus e depois abrem o código de novo para aplicar a ordem.
- O código não desliga outros mods que o seu amigo já tenha. Antes de jogar, desliguem qualquer mod de gameplay que não esteja na coleção.
- Se um amigo já tiver outra versão de um mod, a tela mostra. Atualizem para os dois ficarem iguais.
- Um mod que você instalou por arquivo, sem ligação com o Nexus, vai só como link ou nome.

O próprio Soulbrandt avisa que o co-op com mods pode ter problemas, como inimigos faltando ou travamentos. Se algo der errado, desliguem os mods e tentem de novo antes de relatar. Ainda não testamos estes mods em co-op.

## Como ler as tabelas

**Servidor padrão:** o que o Soulbrandt deve fazer com o servidor público com o mod ligado. O Seamless co-op não é afetado.

- **Continua:** o mod só muda visual, som ou texto.
- **Desliga:** o mod muda o gameplay. Ainda dá para jogar com amigos no Seamless co-op.
- **?:** a página não deixa claro.

**Conferido:** de onde vem a informação.

- **Carregado no jogo:** ligamos o mod no Soulbrandt e ele carregou. Os detalhes estão embaixo da tabela.
- **Arquivos:** baixamos e olhamos os arquivos, mas ainda não rodamos no jogo.
- **Autor:** a própria página diz que o mod é para o Soulbrandt ou foi testado nele.
- **Só a página:** lemos a página e mais nada.

Dois mods que mudam o mesmo arquivo podem conflitar, mesmo que cada um funcione sozinho. O Soulbrandt junta sozinho parâmetros, textos e arquivos de equipamento. Nos outros arquivos, vale o mod que estiver mais acima na lista.

## Deve funcionar

| Mod | Autor | Servidor padrão | Conferido | Observação |
|---|---|---|---|---|
| [Boletaria Reborn Graphics Pack](https://www.nexusmods.com/demonssouls/mods/11) | Vahellis | Continua | Só a página |  |
| [Gray outline removal](https://www.nexusmods.com/demonssouls/mods/8) | SonofUgly | Continua | Só a página |  |
| [Lens Flare Fix for RPCS3 and Depth of Field disabled](https://www.nexusmods.com/demonssouls/mods/3) | Vahellis | Continua | Só a página |  |
| [Hi-Res Font Update with Button Glyphs](https://www.nexusmods.com/demonssouls/mods/53) | SJalltheway5 - SonofUgly | Continua | Só a página |  |
| [High Resolution Font](https://www.nexusmods.com/demonssouls/mods/7) | SonofUgly | Continua | Só a página | Passos separados para NA e EU |
| [HD Equipment Textures](https://www.nexusmods.com/demonssouls/mods/141) | Boczekek | Continua | Só a página |  |
| [Royal HUD](https://www.nexusmods.com/demonssouls/mods/57) | Bazelard | Continua | Só a página | Troca o arquivo inteiro de texturas do menu |
| [Demon's Souls PC Remaster](https://www.nexusmods.com/demonssouls/mods/106) | fromsoftserve | Desliga | Carregado no jogo | Também muda arquivos de layout dos mapas, então o Soulbrandt joga offline. O preset do ReShade é opcional e separado |
| [Demon's Souls Remake icons port](https://www.nexusmods.com/demonssouls/mods/27) | EddyHg80 - Alexandriel | Continua | Só a página | Troca o arquivo inteiro de texturas do menu |
| [Unofficial Patches](https://www.nexusmods.com/demonssouls/mods/19) | Vahellis | Desliga | Só a página |  |
| [Xbox Controller GUI Prompts](https://www.nexusmods.com/demonssouls/mods/25) | RockNRyder | Continua | Só a página |  |
| [Enhanced Face Textures](https://www.nexusmods.com/demonssouls/mods/112) | Boczekek | Continua | Só a página |  |
| [Remove Depth of Field - PS3](https://www.nexusmods.com/demonssouls/mods/1) | Vahellis | Continua | Só a página |  |
| [Xbox UI prompts and HD font (EU ver included)](https://www.nexusmods.com/demonssouls/mods/30) | EddyHg80 - SonofUgly | Continua | Só a página | Versões NA e EU |
| [Cheat Starting Class](https://www.nexusmods.com/demonssouls/mods/2) | Vahellis | Desliga | Só a página | Precisa de um save novo |
| [Fortnite Dance Gesture](https://www.nexusmods.com/demonssouls/mods/16) | Dropoff | Desliga | Só a página |  |
| [Open Nexus Pantheon](https://www.nexusmods.com/demonssouls/mods/18) | Vahellis | Desliga | Só a página |  |
| [Soul Value Icons](https://www.nexusmods.com/demonssouls/mods/51) | ZeusOfTheCrows | Continua | Só a página | Troca o arquivo inteiro de texturas do menu |
| [The Nexus Reimagined](https://www.nexusmods.com/demonssouls/mods/136) | Boczekek | ? | Só a página | Modelos, luz e músicas novos. Deixe acima de outros mods de iluminação |
| [Forgiving Crystal Lizard Respawn](https://www.nexusmods.com/demonssouls/mods/110) | ottstein | Desliga | Só a página |  |
| [Level for free](https://www.nexusmods.com/demonssouls/mods/100) | Jonnno | Desliga | Só a página |  |
| [Demon's Souls Multiplayer Overhaul](https://www.nexusmods.com/demonssouls/mods/120) | Team Sleepy | Desliga | Só a página | O autor só testou no RPCS3 com RPCN. Não se sabe como as mudanças de co-op se comportam aqui |
| [XBOX Controller GUI Prompts from Dark Souls Remastered and Graphics Fixes](https://www.nexusmods.com/demonssouls/mods/45) | TequilaSunset41 | Continua | Só a página | Só para a versão NA (BLUS30443). Os ícones para o RPCS3 não fazem nada aqui |
| [Removed Armor Restrictions](https://www.nexusmods.com/demonssouls/mods/77) | Valer8DeS | Desliga | Só a página |  |
| [Damage reduction mod](https://www.nexusmods.com/demonssouls/mods/93) | Nikolay97 | Desliga | Só a página |  |
| [Demon's Souls Remake Opening](https://www.nexusmods.com/demonssouls/mods/23) | aAnonim01 | Continua | Só a página |  |
| [Consumables Weight Nothing](https://www.nexusmods.com/demonssouls/mods/137) | MarkusOfLondor | Desliga | Só a página |  |
| [Modern Roll for DeS](https://www.nexusmods.com/demonssouls/mods/113) | Nikolay97 | Desliga | Só a página | Muda as animações do jogador. Pode conflitar com outros mods de animação |
| [Modern Loading Screens With Tips](https://www.nexusmods.com/demonssouls/mods/71) | Boczekek | Continua | Só a página |  |
| [Demon's Souls Remake OST](https://www.nexusmods.com/demonssouls/mods/84) | Jervan13 | Continua | Só a página |  |
| [Maiden in Black Retexture](https://www.nexusmods.com/demonssouls/mods/63) | Boczekek | ? | Só a página |  |
| [Subtle Soul Form Effect](https://www.nexusmods.com/demonssouls/mods/111) | Boczekek | Continua | Só a página |  |
| [Mr. Saturn's QOL Overhaul](https://www.nexusmods.com/demonssouls/mods/155) | ME | Desliga | Só a página |  |
| [Dublagem Demon's Souls Oficial Para Playstation 3](https://www.nexusmods.com/demonssouls/mods/148) | Wanna Now Productions | Continua | Só a página | Vozes em português. Versão americana ou europeia |
| [Seamless Skip Into Logos](https://www.nexusmods.com/demonssouls/mods/73) | HugAMuffin | Continua | Só a página |  |
| [Demon's Souls (remake) Archstone pics](https://www.nexusmods.com/demonssouls/mods/36) | LeandAquin | Continua | Só a página |  |
| [Monk's Head Wrappings from Once Royal Mistress](https://www.nexusmods.com/demonssouls/mods/15) | gideovame | Desliga | Só a página |  |
| [Demon's Souls Remake Loading Screens](https://www.nexusmods.com/demonssouls/mods/85) | Jervan13 | Continua | Só a página |  |
| [Penetrator Armor Set](https://www.nexusmods.com/demonssouls/mods/98) | Boczekek | ? | Só a página |  |
| [Demon's Souls - Demastered](https://www.nexusmods.com/demonssouls/mods/142) | thegreatgramcracker | Desliga | Arquivos | Todos os arquivos vão para lugares que o jogo usa. Também muda personagens e objetos, então o servidor padrão desliga. Não se sabe se o filtro de PSX, um shader de PS3, aparece |
| [Tell All Restoration (Cut NPC)](https://www.nexusmods.com/demonssouls/mods/59) | king bore haha | Desliga | Só a página |  |
| [Primeval Demon - Pantheon Door - Monk's Head Wrappings Tweaks](https://www.nexusmods.com/demonssouls/mods/134) | SkullFire58 | Desliga | Só a página | Tem arquivos opcionais para o Tell All (59) e o Return to the Tutorial (68) |
| [Walk Through Walls](https://www.nexusmods.com/demonssouls/mods/12) | Vahellis | Desliga | Só a página |  |
| [Restored Tutorial (Second Level)](https://www.nexusmods.com/demonssouls/mods/65) | Valer8DeS | Desliga | Só a página |  |
| [Return to the Tutorial](https://www.nexusmods.com/demonssouls/mods/68) | Valer8DeS | Desliga | Só a página |  |
| [Text Simplifier and Consistency Fixer](https://www.nexusmods.com/demonssouls/mods/24) | Wudchuk | Continua | Só a página |  |
| [Fluted Touchup](https://www.nexusmods.com/demonssouls/mods/72) | HugAMuffin | Continua | Só a página | Tem um patch para o Removed Armor Restrictions (77): deixe acima dele |
| [Boletaria Revisited Overhaul](https://www.nexusmods.com/demonssouls/mods/173) | Gerco | Desliga | Só a página |  |
| [Remastered Claymore](https://www.nexusmods.com/demonssouls/mods/138) | Boczekek | Continua | Só a página |  |
| [World Tendency Gray outline Removal](https://www.nexusmods.com/demonssouls/mods/146) | Carvaforever - SJalltheway5 | Continua | Só a página | Correção para o Gray outline removal (8) |
| [XBOX controller GUI](https://www.nexusmods.com/demonssouls/mods/41) | rossmoss | Continua | Só a página |  |
| [Enemy Spawn Remixed](https://www.nexusmods.com/demonssouls/mods/13) | Vahellis | Desliga | Só a página |  |
| [Summer Graphics Pack](https://www.nexusmods.com/demonssouls/mods/9) | Vahellis | Continua | Só a página |  |
| [DesRUI](https://www.nexusmods.com/demonssouls/mods/55) | Xof\_SPETSNAZ | Continua | Só a página | Troca o arquivo inteiro de texturas do menu |
| [Detailed Item Descriptions](https://www.nexusmods.com/demonssouls/mods/150) | Scholeric | Continua | Só a página |  |
| [Weightless Upgrade Materials](https://www.nexusmods.com/demonssouls/mods/153) | Scholeric | Desliga | Só a página |  |
| [Lost Soul Arts](https://www.nexusmods.com/demonssouls/mods/143) | astrichthyes | Desliga | Só a página | O autor recomenda um save novo |
| [Tower Knight Armor Set](https://www.nexusmods.com/demonssouls/mods/105) | Boczekek | ? | Só a página |  |
| [Quick Loot](https://www.nexusmods.com/demonssouls/mods/82) | HugAMuffin | Desliga | Só a página | Muda as animações do jogador. Pode conflitar com outros mods de animação |
| [Demon's Sounds (Remake OST Mod)](https://www.nexusmods.com/demonssouls/mods/61) | Marcello | Continua | Só a página | A página avisa de travamentos quando uma música repete |
| [DeS Remake inspired Penetrator retexture](https://www.nexusmods.com/demonssouls/mods/64) | Boczekek | ? | Só a página |  |
| [Rings of Magical Sharpness and Dumbness icon fix](https://www.nexusmods.com/demonssouls/mods/33) | daedrixxx2 | ? | Só a página |  |
| [Clean HUD](https://www.nexusmods.com/demonssouls/mods/56) | Arcodeaus | Continua | Só a página | Troca o arquivo inteiro de texturas do menu |
| [Red and Blue-Eye Knight Set](https://www.nexusmods.com/demonssouls/mods/99) | Boczekek | Continua | Só a página |  |
| [Burial Knight Set (DS3 cut content armor)](https://www.nexusmods.com/demonssouls/mods/95) | Boczekek | Continua | Só a página |  |
| [Ultimate UI for Demon's Souls](https://www.nexusmods.com/demonssouls/mods/156) | Majood7 aka Sharky | Continua | Só a página |  |
| [Polish Translation for Demon's Souls - Spolszczenie](https://www.nexusmods.com/demonssouls/mods/103) | Boczekek | Continua | Só a página | Polonês. Troca o texto e as fontes em inglês |
| [Custom loading screen](https://www.nexusmods.com/demonssouls/mods/40) | rossmoss | Continua | Só a página |  |
| [Maneater Fail-safe](https://www.nexusmods.com/demonssouls/mods/119) | Valer8DeS | Desliga | Só a página |  |
| [Fat Roll While Burdened And In Swamp](https://www.nexusmods.com/demonssouls/mods/83) | HugAMuffin | Desliga | Só a página | Muda as animações do jogador. Pode conflitar com outros mods de animação |
| [Nightmare of Boletaria - Challenge Mode](https://www.nexusmods.com/demonssouls/mods/5) | Vahellis | ? | Só a página | Duas partes: o pacote gráfico é só visual, o modo desafio é gameplay |
| [Cinematic intro fluted knight set](https://www.nexusmods.com/demonssouls/mods/60) | Rackknarockk | Continua | Só a página |  |
| [True Death](https://www.nexusmods.com/demonssouls/mods/109) | Valer8DeS | Desliga | Só a página |  |
| [DS3 Knight Set for Demon's Souls](https://www.nexusmods.com/demonssouls/mods/69) | Boczekek | Continua | Só a página |  |
| [Demon's Souls Sound Effect Mod](https://www.nexusmods.com/demonssouls/mods/58) | Arcodeaus | Continua | Só a página |  |
| [Infinite Economic Stone of Ephemeral Eyes from Patches](https://www.nexusmods.com/demonssouls/mods/94) | Nikolay97 | Desliga | Só a página |  |
| [Golden Fluted Set - Male and Female](https://www.nexusmods.com/demonssouls/mods/10) | Vahellis | Continua | Só a página |  |
| [One Punch Man Mode](https://www.nexusmods.com/demonssouls/mods/14) | Vahellis | Desliga | Só a página |  |
| [Restored QuickStep](https://www.nexusmods.com/demonssouls/mods/149) | Solid Ketchup | Desliga | Só a página |  |
| [Russia Localization](https://www.nexusmods.com/demonssouls/mods/180) | RockeyLol | Continua | Só a página | Texto em russo. A página diz que abre nas versões EU, US, JP e asiática |
| [Demon's Souls Remake Main menu Cinematic](https://www.nexusmods.com/demonssouls/mods/168) | Raelsh | Continua | Só a página |  |
| [Dragonslaying greatsword](https://www.nexusmods.com/demonssouls/mods/147) | GERC0 | Continua | Só a página |  |
| [Red's Rebalance](https://www.nexusmods.com/demonssouls/mods/170) | Red | Desliga | Só a página |  |
| [Holy Catalyst](https://www.nexusmods.com/demonssouls/mods/101) | ottstein | Desliga | Só a página |  |
| [Hoplite Shield](https://www.nexusmods.com/demonssouls/mods/97) | Boczekek | Continua | Só a página |  |
| [Nintendo Switch (SNES) Style Controller Button Prompts](https://www.nexusmods.com/demonssouls/mods/47) | ZeusOfTheCrows | Continua | Só a página | Versões NA e EU |
| [Improved scalings of every weapon and Spells take one slot](https://www.nexusmods.com/demonssouls/mods/167) | Amygdalbritas | Desliga | Só a página |  |
| [Demon's Souls Buffs N' Stuff](https://www.nexusmods.com/demonssouls/mods/162) | Jasler777 | Desliga | Só a página | A página diz que deve ser jogado no RPCS3 |
| [Peaceful Boletaria](https://www.nexusmods.com/demonssouls/mods/123) | Valer8DeS | Desliga | Só a página |  |
| [SL1 Starting Classes](https://www.nexusmods.com/demonssouls/mods/152) | Scholeric | Desliga | Só a página |  |
| [Demon's Souls English Retranslation](https://www.nexusmods.com/demonssouls/mods/191) | EndoftheDragonsphere | Continua | Só a página |  |
| [Vaporwave Graphics Pack](https://www.nexusmods.com/demonssouls/mods/6) | Vahellis | Continua | Só a página |  |
| [Explore Far away Boletarian City Mod](https://www.nexusmods.com/demonssouls/mods/67) | Crest | Desliga | Só a página |  |
| [No Helmet Mod](https://www.nexusmods.com/demonssouls/mods/92) | Crest | Desliga | Só a página |  |
| [Maximum Tier and NG Mod for Demon's Souls](https://www.nexusmods.com/demonssouls/mods/104) | Nikolay97 | Desliga | Só a página |  |
| [Infinite Curse Weapon and Always-On Rat Buff](https://www.nexusmods.com/demonssouls/mods/163) | Tomaspro444 | Desliga | Só a página |  |
| [Silver Heater Shield](https://www.nexusmods.com/demonssouls/mods/75) | HugAMuffin | Continua | Só a página |  |
| [PC - MKB Icons and Custom Input Config](https://www.nexusmods.com/demonssouls/mods/181) | FredMCGamer | Continua | Só a página | O arquivo de controles do RPCS3 não faz nada aqui |
| [Latin American Spanish version of main cinematics](https://www.nexusmods.com/demonssouls/mods/169) | Raelsh | Continua | Só a página |  |
| [Infusions unlocked](https://www.nexusmods.com/demonssouls/mods/185) | Gerco | Desliga | Só a página |  |
| [Old Dragon Slayer Ornstein](https://www.nexusmods.com/demonssouls/mods/96) | Boczekek | ? | Só a página |  |
| [Memeish Sound Mod](https://www.nexusmods.com/demonssouls/mods/144) | FunnyBones777 | Continua | Só a página |  |
| [1 HP Challenge Mode - Vanilla](https://www.nexusmods.com/demonssouls/mods/4) | Vahellis | Desliga | Só a página | Precisa de um save novo |
| [Demos's Souls Consumed by Despair](https://www.nexusmods.com/demonssouls/mods/190) | GGshlepa | Desliga | Só a página |  |
| [Magic Scaling Moonlight Sword](https://www.nexusmods.com/demonssouls/mods/199) | Serbagz | Desliga | Autor | Feito para o Soulbrandt |
| [Dark Silver Purple Edition](https://www.nexusmods.com/demonssouls/mods/66) | rbkabe | Continua | Só a página |  |
| [Restored 6th Archstone (Model Only)](https://www.nexusmods.com/demonssouls/mods/201) | Krayfaus | Desliga | Só a página |  |

**O que testamos**

- **Demon's Souls PC Remaster:** Soulbrandt 0.2.2, 21/12/2026: carrega e aparece no Nexus. Não foi jogado além disso.

## Precisa de um passo a mais

| Mod | Autor | Servidor padrão | Conferido | Observação |
|---|---|---|---|---|
| [Better Archstones](https://www.nexusmods.com/demonssouls/mods/32) | colorsolid | Desliga | Carregado no jogo | Feito para o programa DeSPatcher. Por enquanto, só uma ferramenta de linha de comando do projeto monta o mod com os arquivos do seu jogo; fazer isso no próprio Instalar está em andamento. A página também cita arquivos de script prontos |
| [Demon's Souls Multiplayer Overhaul (Adjusted)](https://www.nexusmods.com/demonssouls/mods/184) | xTheSymPhoNic | Desliga | Só a página | Versão ajustada do Multiplayer Overhaul (120). A página pode pedir para instalar aquele antes. O caminho de pasta dela é de outra versão do jogo |
| [FreeCam Teleport (RPCS3 patch)](https://www.nexusmods.com/demonssouls/mods/187) | Vergervan | Desliga | Só a página | Arquivo de patch do RPCS3. O Soulbrandt lê esse formato, mas nem todo patch é aplicado |
| [Luck and Drop Rate Fixes](https://www.nexusmods.com/demonssouls/mods/197) | EURONOMOS | Desliga | Só a página | Arquivo de patch do RPCS3, que o Soulbrandt lê (nem todo patch é aplicado). A mudança opcional de drops precisa do editor Smithbox |
| [Offline Monks Head Collar and Head Wrappings (Soulbrandt)](https://www.nexusmods.com/demonssouls/mods/200) | RaptorMelonMods | Desliga | Autor | Vem como patch xdelta, que você aplica antes no seu arquivo de parâmetros (passos na página). A página diz que foi testado com o Soulbrandt 0.2.1 |

**O que testamos**

- **Better Archstones:** Soulbrandt 0.2.2, 21/12/2026: o mod montado carrega. A lista nova dos archstones não foi conferida.

## Ainda não

| Mod | Autor | Servidor padrão | Conferido | Observação |
|---|---|---|---|---|
| [DemonsSouls Item Randomiser](https://www.nexusmods.com/demonssouls/mods/22) | Keeko | Desliga | Arquivos | Um programa de Windows que embaralha o seu arquivo de parâmetros. Instalar o download como está não faz nada |
| [Unisex Armor Simplified](https://www.nexusmods.com/demonssouls/mods/114) | ottstein | Desliga | Arquivos | O script .bat copia 148 arquivos de armadura do seu próprio jogo. Instalar o download como está não faz nada. Dá para adaptar: o script só copia e renomeia arquivos |
| [Demon's Souls Rusted Embers unfinished Edition](https://www.nexusmods.com/demonssouls/mods/122) | ZikSkullfall | Desliga | Arquivos | Quase todos os arquivos estão prontos. Um arquivo da área nova está travado para o PS3, e o Soulbrandt não lê arquivos de mod travados, então pode recusar o mod do jeito que vem. O patch opcional do programa para essa área é um xdelta, ainda não testado |
| [Demon's Souls Omni-Directional Rolling Mod](https://www.nexusmods.com/demonssouls/mods/192) | hamzafallahi | Desliga | Arquivos | Arquivo de patch do RPCS3. Ele acrescenta código novo ao programa do jogo, e o Soulbrandt diz que ainda não monta esse tipo de patch |
| [Storm Ruler Anywhere](https://www.nexusmods.com/demonssouls/mods/44) | colorsolid | Desliga | Arquivos | Feito para o programa DeSPatcher, como o Better Archstones (32), mas em outro formato, que o gerenciador ainda não lê. Já inclui viajar entre archstones |
| [Customizable Keyboard and Mouse Icons for Demon's Souls](https://www.nexusmods.com/demonssouls/mods/179) | NecroDiablo | Continua | Só a página | Montado por uma ferramenta .bat, e precisa do Gray outline removal (8) |

## Feito para outra versão do jogo

| Mod | Autor | Servidor padrão | Conferido | Observação |
|---|---|---|---|---|
| [Demon's Souls (remake) icons port](https://www.nexusmods.com/demonssouls/mods/35) | LeandAquin | Continua | Só a página | Página escrita para o BLES00932. Troca o arquivo inteiro de texturas do menu |
| [HD Spanish Fonts and Xbox buttons on menu](https://www.nexusmods.com/demonssouls/mods/46) | Mora2403 - Vahellis - SJalltheway5 - SonofUgly - EddyHg80 - NakuNeko | Continua | Só a página | Feito para o BLES00932 (espanhol) |
| [Archstone Mod and Other changes REAMAKE](https://www.nexusmods.com/demonssouls/mods/37) | LeandAquin | Continua | Só a página | Página escrita para o BLES00932. Troca o arquivo inteiro de texturas do menu |
| [Demon's Souls - Nova Traducao PT-BR](https://www.nexusmods.com/demonssouls/mods/182) | AudaxTenebra e IvoryMage | Continua | Só a página | A página recomenda a versão europeia |
| [RUS Xbox buttons for rus version](https://www.nexusmods.com/demonssouls/mods/54) | Zinerka | Continua | Só a página | Para uma versão russa do jogo |
| [Improved French texts](https://www.nexusmods.com/demonssouls/mods/52) | McJ0hns0n | Continua | Só a página | Feito para o BLES00932 (francês) |
| [Ascended Demon's Souls](https://www.nexusmods.com/demonssouls/mods/188) | vanbuinen | Desliga | Só a página | Mudança geral do jogo para o BLES00932 |
| [Demons Souls en catala - PS3](https://www.nexusmods.com/demonssouls/mods/186) | jagerjulia | Continua | Só a página | Troca as pastas de texto em espanhol |

## Não se sabe

| Mod | Autor | Servidor padrão | Conferido | Observação |
|---|---|---|---|---|
| [HemEnv Lighting mod](https://www.nexusmods.com/demonssouls/mods/70) | Crest | ? | Só a página | A página não diz quais arquivos ele muda |
| [More Transparent Spirit Form Glow](https://www.nexusmods.com/demonssouls/mods/157) | Arthandas | Continua | Só a página | Muda um shader feito para o PS3. Não se sabe se o Soulbrandt usa |
| [Demon's Souls Italian Translation Remake](https://www.nexusmods.com/demonssouls/mods/140) | Steniichi | Continua | Só a página | Texto em italiano. A página não diz para qual versão do jogo é |
| [Kuwahara Filter (PS3) (NO-RESHADE)](https://www.nexusmods.com/demonssouls/mods/161) | NPO | Continua | Só a página | Shader escrito para o PS3. Não se sabe se o Soulbrandt usa |

## Não é mod para o Soulbrandt

| Mod | Autor | Por quê |
|---|---|---|
| [(OBSOLETE) Missing Geometry Fix (RPCS3)](https://www.nexusmods.com/demonssouls/mods/39) | SJalltheway5 | Correção para o RPCS3. O autor marcou como obsoleta |
| [Ultimate ReShade Pack by Boczekek](https://www.nexusmods.com/demonssouls/mods/172) | Boczekek | Preset do ReShade. O ReShade é um programa separado, que você instala por conta própria |
| [Boletaria Embers - ReShade](https://www.nexusmods.com/demonssouls/mods/28) | TheMightyOreo | Preset do ReShade. O ReShade é um programa separado, que você instala por conta própria |
| [Demon's Souls Remastered ReShade](https://www.nexusmods.com/demonssouls/mods/42) | DarknessRadio | Preset do ReShade. O ReShade é um programa separado, que você instala por conta própria |
| [SL1 Savegame for PvP - all items and magic](https://www.nexusmods.com/demonssouls/mods/108) | ottstein | É um save, não um mod |
| [Dark-Themed icons and backgrounds for RPCS3 and Steam](https://www.nexusmods.com/demonssouls/mods/102) | Boczekek | Ícones para as bibliotecas do RPCS3 e do Steam |
| [Demon's Souls Remake (PS5) Cheat Table for KytyPS5](https://www.nexusmods.com/demonssouls/mods/198) | awesome5mc | Para o remake de PS5, não para o jogo de PS3 |
| [Demon's Souls cheat table](https://www.nexusmods.com/demonssouls/mods/196) | Raysikk | Tabela do Cheat Engine feita para o Soulbrandt. Funciona por fora do jogo, então não há o que instalar como mod |
| [How to Mod Demon's Souls](https://www.nexusmods.com/demonssouls/mods/21) | Vahellis | Um tutorial de criação de mods, não um mod |
| [Demon's Souls Seamless Co-op](https://www.nexusmods.com/demonssouls/mods/189) | himingal | O instalador dele altera o RPCS3 |
| [Move camera with mouse and change FOV for rpcs3 Demon's Souls](https://www.nexusmods.com/demonssouls/mods/175) | imedved | Script do Cheat Engine para o RPCS3 |
| [Save Editor for Demon's Souls](https://www.nexusmods.com/demonssouls/mods/195) | TheDVMN | Editor de saves do RPCS3, não um mod |
| [Demon's Souls Mod Manager](https://www.nexusmods.com/demonssouls/mods/174) | Gerco | Outro gerenciador de mods, não um mod |
| [UI Mask for Reshade](https://www.nexusmods.com/demonssouls/mods/145) | RaketiTRB | Arquivo de máscara para o ReShade, um programa separado |
| [ReShade](https://www.nexusmods.com/demonssouls/mods/117) | Mint | Preset do ReShade. O ReShade é um programa separado, que você instala por conta própria |
| [Demon's Souls saves begining of first NG RPCS3](https://www.nexusmods.com/demonssouls/mods/159) | Yugi939 | É um save, não um mod |
| [UI Mask for Royal HUD](https://www.nexusmods.com/demonssouls/mods/178) | KingOfWormsDFU | Arquivo de máscara para o ReShade, um programa separado |
| [ReShadePreset](https://www.nexusmods.com/demonssouls/mods/158) | ReShade | Preset do ReShade. O ReShade é um programa separado, que você instala por conta própria |
| [Vanilla like ReShade](https://www.nexusmods.com/demonssouls/mods/160) | Rioga | Preset do ReShade. O ReShade é um programa separado, que você instala por conta própria |
| [(OBSELETE) Lacari's Notebook - Ray-Traced preset](https://www.nexusmods.com/demonssouls/mods/171) | Federal Bureau of Investigation | Preset do ReShade. O ReShade é um programa separado, que você instala por conta própria |
| [MR NOOP](https://www.nexusmods.com/demonssouls/mods/194) | ALAJMImods | Para o remake de PS5, não para o jogo de PS3 |

## Sobre esta lista

- Cada página foi lida uma vez, em 23/12/2026. Mods mudam, então confira a página do mod antes de instalar.
- Nenhum arquivo de mod fica hospedado aqui. Os nomes levam ao Nexus Mods, e todo o crédito é dos autores.
- Estar nesta lista, ou em "Não é mod para o Soulbrandt", não diz nada sobre a qualidade do mod.
