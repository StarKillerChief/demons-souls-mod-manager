# Privacidade

[English](PRIVACY.md)

**Não temos servidor e não coletamos nada sobre você.** O Demon's Souls Mod Manager não tem estatísticas de uso, rastreamento nem conta própria. O código é aberto, com licença MIT, e qualquer pessoa pode conferir.

## Sua conta do Nexus

| | O que acontece |
|---|---|
| **Chave (API Key)** | Fica salva só no seu PC, criptografada pelo Windows para o seu usuário, para você não precisar colar toda vez. Só é enviada ao Nexus. Nós nunca a recebemos. |
| **Senha** | Você digita só na página do próprio Nexus. O Mod Manager não lê nem salva. |
| **Nome e situação Premium** | O Mod Manager lê do Nexus para mostrar na janela. Nunca são enviados a nós nem anotados no registro. |
| **Janela do Nexus dentro do Mod Manager** | É uma página de navegador normal. Os cookies do login ficam na pasta do Mod Manager, no seu PC, como em qualquer navegador. |

**Sair do Nexus** apaga a chave salva e limpa o perfil da janela do Nexus, inclusive os cookies. Você também pode cancelar a chave na [página de chaves do Nexus](https://www.nexusmods.com/settings/api-keys).

## O que fica no seu PC

Sua lista de mods, a ordem, as coleções, as configurações, os pontos de restauração e um registro do que o Mod Manager fez. Também os arquivos de mods que ele baixou ou instalou (para reinstalar e voltar), as imagens mostradas na janela e o perfil da janela do Nexus.

## Sua pasta Downloads

O Mod Manager olha nela em dois casos: quando você abre **Instalar do computador**, que lista os `.zip`, `.7z` e `.rar` recentes de lá, e enquanto uma fila de download espera um arquivo que você pega no seu navegador. Nada dessa pasta é enviado para lugar nenhum.

## Com quem o Mod Manager se conecta

- **Nexus Mods**, para procurar, mostrar e baixar mods (`nexusmods.com`, a página de login `users.nexusmods.com` e os servidores de download, `nexus-cdn.com`).
- **GitHub**, para ver se há versões novas, se atualizar quando você pedir, baixar mods publicados lá, mostrar as fotos e o texto da página do próprio mod lá (`githubusercontent.com`) e, quando você abre Explorar, ler a nossa lista de mods e procurar os repositórios dos autores que estão nela.
- **YouTube**, só para mods que têm vídeo na página: a imagem de prévia (`i.ytimg.com`) quando você olha o mod, e o vídeo (`youtube-nocookie.com`, o player do YouTube que não usa cookies de rastreamento até você dar play) quando você manda tocar. O player não guarda cookies nem histórico depois de fechar.
- **Catálogos que você mesmo adicionar**, se adicionar algum.

A janela do Nexus dentro do Mod Manager usa o motor WebView2 (Edge) do Windows. A página do Nexus carrega nela tudo o que o Nexus colocar, como no seu navegador, e o motor é da Microsoft, com a política de privacidade da Microsoft.

Como qualquer site, esses serviços veem o seu endereço IP e têm as próprias políticas de privacidade.

## Relatórios de problema

O relatório é um arquivo criado no seu PC. Nada é enviado sozinho: você decide se quer anexar a uma issue. Ele lista seus mods, a ordem, os conflitos, o registro do Mod Manager e as pastas usadas pelo jogo, com a sua pasta de usuário do Windows trocada por `%USERPROFILE%` e o seu nome de usuário do Windows, onde aparecer em outro lugar, por `%USERNAME%`. A sua chave do Nexus nunca entra. As issues do GitHub são públicas, então olhe o arquivo antes de anexar. O botão que abre uma issue nova coloca o texto dela no endereço da página (versões do Mod Manager e do Soulbrandt, o mod relatado e o código do seu conjunto de mods, se você não desmarcar), então o GitHub recebe isso quando a página abre, antes de você enviar.
