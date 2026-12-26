<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="assets/brand/logo-dark.png">
    <img alt="Demon's Souls Mod Manager" src="assets/brand/logo-light.png" width="640">
  </picture>
</p>

<p align="center">
  <a href="README.md"><img alt="English (current)" src="https://img.shields.io/badge/English-b5342c?style=for-the-badge"></a>
  <a href="README.pt-BR.md"><img alt="Português (Brasil)" src="https://img.shields.io/badge/Portugu%C3%AAs%20(Brasil)-3b424c?style=for-the-badge"></a>
</p>

<p align="center">
  <b>Install, order and undo mods for Soulbrandt, the native PC port of Demon's Souls.</b><br>
  Unofficial fan project. No game files included.
</p>

<p align="center">
  <img alt="Status: in testing" src="https://img.shields.io/badge/status-in%20testing-8d6b2f?style=flat-square">
  <img alt="Windows 10 and 11" src="https://img.shields.io/badge/Windows-10%20%7C%2011-2f5d86?style=flat-square">
  <img alt="Interface in English and Brazilian Portuguese" src="https://img.shields.io/badge/interface-EN%20%7C%20PT--BR-2f5d86?style=flat-square">
  <a href="LICENSE"><img alt="MIT licence" src="https://img.shields.io/badge/licence-MIT-4b5560?style=flat-square"></a>
</p>

![The Library: your mods in load order, with what each one changes](docs/images/library-en.png)

## What it does

- **Install from anywhere.** Drop a `.zip`, `.7z` or `.rar` on the window, or browse Nexus Mods inside the program. Mods made for another tool are adapted as they install, from your own game, when the Mod Manager knows how.
- **Fetches what a mod needs.** It tells you before installing, gets it in the right order, and says when Soulbrandt already does the job.
- **See what a mod really changes.** Each one is marked as fine for the default server or not, by the same rules the game uses.
- **Settle conflicts at a glance.** When two mods change the same file, you see which one wins and can swap the order.
- **Undo anything.** A restore point is saved before each change, and removed mods stay in a trash for 7 days.
- **Share your setup.** One code carries your mods, versions and order. Your friend pastes it and gets the same set.
- **Shuffle the items.** The built-in Item Randomizer moves treasure, drops and shop wares. It changes gameplay, and it is still being tested in the game.
- **Keeps itself up to date.** When a new version is out, one click downloads it, checks it and reopens.
- **Play from the couch.** Every screen works with a controller, the keyboard or the mouse.

<table>
  <tr>
    <td width="50%"><img alt="Browse mods" src="docs/images/explore-en.png"><br><sub><b>Browse.</b> Search, filter and install.</sub></td>
    <td width="50%"><img alt="Collections" src="docs/images/collections-en.png"><br><sub><b>Collections.</b> Your whole setup in one code.</sub></td>
  </tr>
  <tr>
    <td width="50%"><img alt="Restore points" src="docs/images/restore-en.png"><br><sub><b>Restore points.</b> Go back to how it was.</sub></td>
    <td width="50%"><img alt="Install a friend’s collection" src="docs/images/friend-en.png"><br><sub><b>From a friend.</b> See what will be installed before it happens.</sub></td>
  </tr>
</table>

<sub>The mods shown are real pages on Nexus Mods, used here as examples; their names and pictures belong to their authors: <a href="https://www.nexusmods.com/demonssouls/mods/11">Boletaria Reborn</a> and <a href="https://www.nexusmods.com/demonssouls/mods/19">Unofficial Patches</a> (Vahellis), <a href="https://www.nexusmods.com/demonssouls/mods/53">Hi-Res Font Update</a> (SJalltheway5, SonofUgly), <a href="https://www.nexusmods.com/demonssouls/mods/141">HD Equipment Textures</a> (Boczekek), <a href="https://www.nexusmods.com/demonssouls/mods/25">Xbox Controller GUI Prompts</a> (RockNRyder), <a href="https://www.nexusmods.com/demonssouls/mods/106">PC Remaster</a> (fromsoftserve) and <a href="https://www.nexusmods.com/demonssouls/mods/142">Demastered</a> (thegreatgramcracker). They are not part of this project. The window has a neutral look here; with your own game found, the frames and stone come from its files, read on your PC.</sub>

## Download

**The public launch has not happened yet.** There is a [test version](https://github.com/StarKillerChief/demons-souls-mod-manager/releases) for anyone who wants to try it early: it works, but may have rough edges. Use **Watch → Custom → Releases** on this page to hear about new versions.

You will need Windows 10 or 11 and [Soulbrandt](https://github.com/JonathanDC64/Soulbrandt) 0.2.0 or later, set up with your own copy of the game.

## Open source and private

**We have no server and collect nothing about you.** Your Nexus key stays encrypted on your PC and is sent only to Nexus; we never receive it. The code is open for anyone to check. [Read the details](PRIVACY.md).

## Download only from here

The only official place to get this program is the [Releases page of this repository](https://github.com/StarKillerChief/demons-souls-mod-manager/releases). The code is open, so other people can publish changed copies, and we cannot vouch for those. Each release lists the SHA-256 of its file, so you can check that yours is the same.

## Setting up Nexus Mods

To use Nexus Mods in the program you need **a Nexus account** (a free one works) and, for now, **your own personal API key**. You find and choose mods without leaving the program.

1. Create an account on [Nexus Mods](https://www.nexusmods.com), if you do not have one.
2. In the program, choose **Sign in to Nexus**.
3. Open your [API keys page on Nexus](https://www.nexusmods.com/settings/api-keys) and sign in there.
4. At the end of that page, under **Personal API Key**, copy your key. If you have none, create one there.
5. Paste it in the program.

> [!IMPORTANT]
> The key works like a password for your Nexus account. Never use someone else's, and never share yours in a screenshot, a message or a bug report. It is stored encrypted on your PC and sent only to Nexus. If it ever leaks, revoke it on that same page and create a new one.

| Nexus account | How mods install |
|---|---|
| **Premium** | One click on **Install** in the program. |
| **Free** | The Mod Manager opens each file's page in a Nexus window. You click **Slow download** once per file and it installs by itself. **Install from this computer** takes a file you downloaded yourself. |

This is Nexus's rule for downloads, not a limit of the program. You do not need Premium: order, conflicts, collections and restore points work the same with both.

**Later on:** the program is not registered with Nexus yet, so this is a test feature. Once Nexus approves it, the plan is to sign in through the Nexus website, with no key to copy. You will still need a Nexus account.

## Which mods work

We read the page of every Demon's Souls mod on Nexus and sorted all 151 by whether they should work with Soulbrandt.

**[See the compatibility list](docs/mod-compatibility.md)**. Most of it is an estimate from the mod pages, not from playing, and each row says how it was checked. Reports from players and mod authors are welcome.

## Playing online with mods

**Every mod that works in Soulbrandt can also be used online with friends, in Seamless co-op, as long as everyone in the party uses the same mods.** Mods that change gameplay only turn off the default server.

**Collections make that easy:**

1. Open **Collections** and copy your code.
2. Your friend pastes it into their Mod Manager and sees what will be installed.
3. The Mod Manager gets the same mods, in the same file versions, and puts them in the same load order.

Nexus Premium accounts download everything at once. Free accounts click **Slow download** once per file in the Nexus window, and the order is applied at the end. The code does not turn off other mods your friend already has, so turn off any gameplay mod that is not in the collection.

Soulbrandt warns that co-op with mods can still have problems. [More details in the compatibility list](docs/mod-compatibility.md#playing-online-with-mods).

## Good to know

- **Your game files are never changed.** Mods live in Soulbrandt's own mods folder.
- **Translation.** The game in Brazilian Portuguese is a separate project: [demons-souls-pt-br](https://github.com/StarKillerChief/demons-souls-pt-br). It installs on its own, without the Mod Manager.

## For developers

C++ core with a stable C ABI, a command line tool and an RmlUi + SDL3 window.

[Build and test](docs/development.md) · [Architecture](docs/architecture.md) · [Soulbrandt's mod rules](docs/soulbrandt-contract.md) · [How compatibility is detected](docs/compatibility.md) · [Interface kit](docs/ui-kit.md)

## Contributors

| [**StarKillerChief**](https://github.com/StarKillerChief) | [**Claude**](https://github.com/claude) |
| :---: | :---: |
| Direction, design decisions and testing | Code, interface and documentation (AI, by Anthropic) |

## Credits and licence

MIT licence, see [LICENSE](LICENSE). Third-party code is listed in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md). The font is Old Standard TT (SIL Open Font License 1.1).

Soulbrandt is made by JonathanDC64 and is a separate project.

<sub>This is an unofficial fan project with no connection to Sony Interactive Entertainment, FromSoftware or Atlus. Demon's Souls is a trademark of its owner. No game files are included or distributed; you need your own copy.</sub>
