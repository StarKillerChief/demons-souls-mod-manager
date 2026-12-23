# Checklist de teste: Nexus Mods (marco 4)

Para o Fábio. Você só testa e conta o que viu; não precisa mexer em arquivo nenhum.

**Antes de começar**
- Abra o `desmm-ui.exe` da versão de teste. Se pedir a pasta do Soulbrandt, escolha a de sempre.
- Esta é uma **versão de teste**: o programa ainda não foi registrado no Nexus. Por isso o login é com a **sua chave pessoal**, que você mesmo digita.
- Se algo der errado, use o botão **Relatório de problema** (rodapé) e mande o arquivo, junto com um print.

## 1. Entrar com a sua chave pessoal
1. Crie uma conta no Nexus Mods, se ainda não tiver, e entre no site.
2. No programa, clique em **Entrar no Nexus** (canto direito, acima da lista). Leia o aviso: "Versão de teste: use a sua chave pessoal do Nexus...".
3. Clique em **Abrir a página das chaves**. No site, copie a **Personal API Key** (a chave é só sua: não mande para ninguém, nem para mim).
4. Cole a chave na caixa (ela aparece escondida) e clique em **Entrar**.
- **Bom:** aparece "Conectado ao Nexus como (seu nome)" e o botão no canto vira "Nexus: (seu nome)". O painel diz se a conta é **Premium** ou **gratuita**.
- **Teste também:** cole uma chave errada (por exemplo, mude uma letra): deve aparecer "O Nexus não aceitou essa chave" e nada fica guardado.
- **Sair:** no mesmo painel, **Sair do Nexus** apaga a chave deste PC.

## 2. Navegar
1. Abra a aba **Explorar**.
- **Bom:** aparecem mods do Nexus com **foto** nos cartões, com o selo "Nexus". "GitHub" aparece como **Em breve** (apagado) e o botão **Catálogos** também.
2. Troque entre **Mais baixados / Mais recentes / Atualizados**. Digite uma palavra na busca e aperte **Enter** (ou clique em **Procurar no Nexus**). Clique em **Carregar mais** no fim da lista.
3. Fique de olho: se o Nexus pedir uma pausa, o programa avisa em português com o tempo de espera; não é erro seu.

## 3. A lista de arquivos de um mod
1. Clique num cartão. No painel da direita veja: foto, versão, tamanho, downloads, **Arquivos principais** (escolha um) e **Arquivos opcionais** (marque os que quiser).
2. Veja a linha **Pelo gerenciador**: diz se a página do mod tem o botão "Mod Manager Download". Hoje o Nexus indica que **nenhum** mod de Demon's Souls tem; anote o que você vê no site.
- **Bom:** arquivos `.zip`, `.7z` e `.rar` podem ser instalados; só um arquivo dividido em partes (`.part1.rar`, `.7z.001`) aparece apagado com "ainda não abre aqui".

## 4. Instalar
**Se a sua conta for Premium**
1. Escolha o arquivo principal (e os opcionais), clique em **Instalar**.
- **Bom:** barra de progresso (baixando, conferindo, instalando), depois "Instalado ✓". O mod aparece na Biblioteca, ligado. O painel diz que só o **tamanho** é conferido (o Nexus não publica código de verificação).

**Se a sua conta for gratuita**
1. Clique em **Instalar**. Deve aparecer "Este arquivo precisa do site do Nexus".
2. Clique em **Abrir a página**, baixe o arquivo pelo navegador (botão de download manual).
3. No programa, **Instalar do computador** (ou arraste o arquivo para a janela).
4. Depois, selecione o mod na Biblioteca e clique em **Ligar à página do Nexus**. O endereço já vem preenchido pelo nome do arquivo; clique em **Ligar**.
- **Bom:** o mod passa a mostrar "Nexus" como origem e entra nas atualizações.

**Atualizar:** na Biblioteca, clique em **Procurar atualizações** (só aí o programa pergunta ao Nexus). Se houver versão nova, aparece o botão de atualizar; um ponto de restauração é criado antes.

## 5. Caixa do código de compartilhar (aba Coleções)
1. Aba **Coleções > Compartilhar o meu jogo como coleção**.
- **Bom:** o código aparece **cortado na metade**, terminando com "…" e esmaecendo, para mostrar que continua. À direita, um botão grande **Copiar**; abaixo, **Salvar arquivo…**.
2. Clique em **Copiar**: o botão muda para **Copiado ✓** por um instante. Cole num bloco de notas: deve ser o código **inteiro**.

## 6. A chave dos links do Nexus (cuidado!)
No painel **Entrar no Nexus** há a seção **Links do Nexus** com o botão **Usar este programa para links do Nexus**.

> **Aviso importante:** se o **Mod Organizer 2** (ou o Vortex) já abre os links do Nexus no seu PC, ligar esta chave faz os links passarem a abrir **neste programa**. O painel avisa antes, por exemplo: "Hoje os links do Nexus abrem em Mod Organizer 2 (nxmhandler.exe)...". Nada é trocado sem o seu clique.

1. Antes de clicar, confira que o aviso cita o programa certo.
2. Clique em **Usar este programa...** e veja a mensagem "Pronto: os links do Nexus agora abrem este programa."
3. **Para voltar:** no mesmo painel, clique em **Parar de usar para links do Nexus**. Os links devem **voltar a abrir no Mod Organizer 2**, exatamente como estavam.
4. Teste no Mod Organizer 2 (um botão "Mod Manager Download" de qualquer jogo que ele gerencie) para confirmar que ele voltou a receber os links.
- Se **outro** programa tiver assumido os links enquanto estava ligado, o programa **não mexe em nada** e avisa.
- A chave vale só para o seu usuário do Windows e não pede permissão de administrador.

## O que me contar
- Sua conta era Premium ou gratuita?
- O que apareceu na linha "Pelo gerenciador" e se a página tem o botão "Mod Manager Download"?
- Qualquer mensagem que você não entendeu, com print.
