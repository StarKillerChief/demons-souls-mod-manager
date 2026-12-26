<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="assets/brand/logo-dark.png">
    <img alt="Demon's Souls Mod Manager" src="assets/brand/logo-light.png" width="640">
  </picture>
</p>

<p align="center">
  <a href="README.md"><img alt="English" src="https://img.shields.io/badge/English-3b424c?style=for-the-badge"></a>
  <a href="README.pt-BR.md"><img alt="Português (Brasil) (atual)" src="https://img.shields.io/badge/Portugu%C3%AAs%20(Brasil)-b5342c?style=for-the-badge"></a>
</p>

<p align="center">
  <b>Instale, organize e desfaça mods no Soulbrandt, o port nativo de Demon's Souls para PC.</b><br>
  Projeto de fã, não oficial. Nenhum arquivo do jogo incluso.
</p>

<p align="center">
  <img alt="Situação: em testes" src="https://img.shields.io/badge/situa%C3%A7%C3%A3o-em%20testes-8d6b2f?style=flat-square">
  <img alt="Windows 10 e 11" src="https://img.shields.io/badge/Windows-10%20%7C%2011-2f5d86?style=flat-square">
  <img alt="Interface em português do Brasil e inglês" src="https://img.shields.io/badge/interface-PT--BR%20%7C%20EN-2f5d86?style=flat-square">
  <a href="LICENSE"><img alt="Licença MIT" src="https://img.shields.io/badge/licen%C3%A7a-MIT-4b5560?style=flat-square"></a>
</p>

![A Biblioteca: seus mods na ordem em que carregam, com o que cada um muda](docs/images/library-pt-BR.png)

## O que ele faz

- **Instala de qualquer lugar.** Solte um `.zip`, `.7z` ou `.rar` na janela, ou procure no Nexus Mods sem sair do Mod Manager. Mods feitos para outra ferramenta são adaptados na instalação, a partir do seu jogo, quando o Mod Manager sabe fazer.
- **Busca o que um mod precisa.** Ele avisa antes de instalar, pega na ordem certa e diz quando o Soulbrandt já faz aquilo.
- **Mostra o que cada mod muda de verdade.** Cada um vem marcado como liberado ou não para o servidor padrão, pelas mesmas regras do jogo.
- **Resolve conflitos de um jeito simples.** Se dois mods mexem no mesmo arquivo, você vê qual vence e pode trocar a ordem.
- **Desfaz qualquer coisa.** Antes de cada mudança ele salva um ponto de restauração, e os mods removidos ficam 7 dias na lixeira.
- **Compartilha o seu jogo.** Um código leva os mods, as versões e a ordem. Seu amigo cola e fica com o mesmo conjunto.
- **Embaralha os itens.** O Item Randomizer incluído muda tesouros, drops e itens das lojas. Ele muda a jogabilidade e ainda está em teste dentro do jogo.
- **Se atualiza.** Quando sai uma versão nova, um clique baixa, confere e reabre.
- **Funciona do sofá.** Dá para usar todas as telas com controle, teclado ou mouse.

<table>
  <tr>
    <td width="50%"><img alt="Explorar mods" src="docs/images/explore-pt-BR.png"><br><sub><b>Explorar.</b> Busque, filtre e instale.</sub></td>
    <td width="50%"><img alt="Coleções" src="docs/images/collections-pt-BR.png"><br><sub><b>Coleções.</b> O seu conjunto inteiro em um código.</sub></td>
  </tr>
  <tr>
    <td width="50%"><img alt="Pontos de restauração" src="docs/images/restore-pt-BR.png"><br><sub><b>Restauração.</b> Volte para como estava antes.</sub></td>
    <td width="50%"><img alt="Instalar a coleção de um amigo" src="docs/images/friend-pt-BR.png"><br><sub><b>De um amigo.</b> Veja o que vai ser instalado antes de instalar.</sub></td>
  </tr>
</table>

<sub>Os mods que aparecem são páginas reais do Nexus Mods, usadas aqui como exemplo; os nomes e as imagens são dos autores: <a href="https://www.nexusmods.com/demonssouls/mods/11">Boletaria Reborn</a> e <a href="https://www.nexusmods.com/demonssouls/mods/19">Unofficial Patches</a> (Vahellis), <a href="https://www.nexusmods.com/demonssouls/mods/53">Hi-Res Font Update</a> (SJalltheway5, SonofUgly), <a href="https://www.nexusmods.com/demonssouls/mods/141">HD Equipment Textures</a> (Boczekek), <a href="https://www.nexusmods.com/demonssouls/mods/25">Xbox Controller GUI Prompts</a> (RockNRyder), <a href="https://www.nexusmods.com/demonssouls/mods/106">PC Remaster</a> (fromsoftserve) e <a href="https://www.nexusmods.com/demonssouls/mods/142">Demastered</a> (thegreatgramcracker). Eles não fazem parte deste projeto. A janela está com o visual neutro; quando o Mod Manager encontra o seu jogo, as molduras e a pedra vêm dos arquivos dele, lidos no seu PC.</sub>

## Download

**O lançamento público ainda não aconteceu.** Há uma [versão de teste](https://github.com/StarKillerChief/demons-souls-mod-manager/releases) para quem quiser experimentar antes: ela funciona, mas pode ter falhas. Para saber das novas versões, use **Watch → Custom → Releases** nesta página.

Você vai precisar do Windows 10 ou 11 e do [Soulbrandt](https://github.com/JonathanDC64/Soulbrandt) 0.2.0 ou mais novo, configurado com a sua própria cópia do jogo.

## Código aberto e privacidade

**Não temos servidor e não coletamos nada sobre você.** Sua chave do Nexus fica criptografada no seu PC e só é enviada ao Nexus; nós nunca a recebemos. O código é aberto para qualquer pessoa conferir. [Veja os detalhes](PRIVACY.pt-BR.md).

## Baixe só por aqui

O único lugar oficial para baixar o Mod Manager é a [página de versões deste repositório](https://github.com/StarKillerChief/demons-souls-mod-manager/releases). O código é aberto, então outras pessoas podem publicar cópias modificadas, e não temos como garantir essas cópias. Cada versão mostra o SHA-256 do arquivo, para você conferir se o seu é igual.

## Como configurar o Nexus Mods

Para usar o Nexus Mods no programa você precisa de **uma conta no Nexus** (a gratuita serve) e, por enquanto, da **sua própria chave pessoal (API Key)**. Você procura e escolhe os mods sem sair do Mod Manager.

1. Crie uma conta no [Nexus Mods](https://www.nexusmods.com), se ainda não tiver.
2. No Mod Manager, escolha **Entrar no Nexus**.
3. Abra a [página de chaves do Nexus](https://www.nexusmods.com/settings/api-keys) e entre na sua conta.
4. No fim da página, em **Personal API Key**, copie a sua chave. Se não tiver nenhuma, crie ali mesmo.
5. Cole a chave no Mod Manager.

> [!IMPORTANT]
> A chave funciona como uma senha da sua conta do Nexus. Nunca use a de outra pessoa e nunca mostre a sua em print, mensagem ou relatório de problema. Ela fica criptografada no seu PC e só é enviada ao Nexus. Se ela vazar, cancele nessa mesma página e crie outra.

| Conta no Nexus | Como os mods são instalados |
|---|---|
| **Premium** | Um clique em **Instalar**, dentro do Mod Manager. |
| **Gratuita** | O Mod Manager abre a página de cada arquivo em uma janela do Nexus. Você clica em **Slow download** uma vez por arquivo e ele instala sozinho. **Instalar do computador** serve para um arquivo que você mesmo baixou. |

Essa é uma regra de download do Nexus, não uma limitação do Mod Manager. Você não precisa de Premium: a ordem, os conflitos, as coleções e a restauração funcionam igual nas duas contas.

**Mais para frente:** o Mod Manager ainda não está registrado no Nexus, por isso este é um recurso de teste. Quando o Nexus aprovar, a ideia é entrar pelo próprio site, sem copiar chave nenhuma. A conta no Nexus continua sendo necessária.

## Quais mods funcionam

Lemos a página de cada mod de Demon's Souls no Nexus e separamos os 151 por chance de funcionar no Soulbrandt.

**[Ver a lista de compatibilidade](docs/mod-compatibility.pt-BR.md)**. Quase tudo é estimativa pela página do mod, não por ter jogado, e cada linha diz como foi conferida. Relatos de jogadores e de autores de mods são bem-vindos.

## Jogar online com mods

**Todo mod que funciona no Soulbrandt também pode ser usado online com amigos, no Seamless co-op, desde que todos na partida usem os mesmos mods.** Os mods que mudam a jogabilidade só desligam o servidor padrão.

**As coleções facilitam isso:**

1. Abra **Coleções** e copie o seu código.
2. Seu amigo cola no Mod Manager dele e vê o que vai ser instalado.
3. O Mod Manager pega os mesmos mods, nas mesmas versões de arquivo, e deixa tudo na mesma ordem de carregamento.

Contas Premium do Nexus baixam tudo de uma vez. Em contas gratuitas, você clica em **Slow download** uma vez por arquivo na janela do Nexus, e a ordem é aplicada no final. O código não desliga outros mods que o seu amigo já tenha, então desliguem qualquer mod de jogabilidade que não esteja na coleção.

O Soulbrandt avisa que o co-op com mods ainda pode ter problemas. [Mais detalhes na lista de compatibilidade](docs/mod-compatibility.pt-BR.md#jogar-online-com-mods).

## Bom saber

- **Os arquivos do seu jogo nunca são alterados.** Os mods ficam na pasta de mods do próprio Soulbrandt.
- **Tradução.** O jogo em português é outro projeto: [demons-souls-pt-br](https://github.com/StarKillerChief/demons-souls-pt-br). Ele instala sozinho, sem precisar do Mod Manager.

## Para desenvolvedores

Núcleo em C++ com uma C ABI estável, ferramenta de linha de comando e janela em RmlUi + SDL3. A documentação técnica está em inglês.

[Compilar e testar](docs/development.md) · [Arquitetura](docs/architecture.md) · [Regras de mods do Soulbrandt](docs/soulbrandt-contract.md) · [Como a compatibilidade é detectada](docs/compatibility.md) · [Kit de interface](docs/ui-kit.md)

## Contribuidores

| [**StarKillerChief**](https://github.com/StarKillerChief) | [**Claude**](https://github.com/claude) |
| :---: | :---: |
| Direção, decisões de design e testes | Código, interface e documentação (IA, da Anthropic) |

## Créditos e licença

Licença MIT, veja [LICENSE](LICENSE). O código de terceiros está em [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md). A fonte é a Old Standard TT (SIL Open Font License 1.1).

O Soulbrandt é feito por JonathanDC64 e é um projeto separado.

<sub>Projeto de fã, não oficial, sem ligação com a Sony Interactive Entertainment, a FromSoftware ou a Atlus. Demon's Souls é marca do seu respectivo dono. Nenhum arquivo do jogo é incluído ou distribuído; você precisa da sua própria cópia.</sub>
