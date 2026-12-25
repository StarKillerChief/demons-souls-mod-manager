# Privacy

[Português](PRIVACY.pt-BR.md)

**We have no server, and we do not collect anything about you.** Demon's Souls Mod Manager has no analytics, no telemetry and no account of its own. The source code is public under the MIT licence, so anyone can check this.

## Your Nexus account

| | What happens |
|---|---|
| **API key** | Saved only on your PC, encrypted by Windows for your Windows user, so you do not have to paste it every time. It is sent only to Nexus. We never receive it. |
| **Password** | You type it only on Nexus's own page. The program does not read or save it. |
| **Name and Premium status** | Read from Nexus to show in the window. Never sent to us, never written to the log. |
| **Nexus window inside the program** | It is a normal browser page. Its sign-in cookies stay in the program's folder on your PC, as in any browser. |

**Sign out of Nexus** deletes the saved key and clears the Nexus window's profile, cookies included. You can also revoke the key on your [Nexus API keys page](https://www.nexusmods.com/settings/api-keys).

## What stays on your PC

Your mod list, order, collections, settings, restore points and a log of what the program did. Also the mod files it downloaded or installed from (to reinstall and go back), pictures shown in the window, and the Nexus window's profile.

## Your Downloads folder

The program looks in it in two cases: when you open **Install from this computer**, which lists the recent `.zip`, `.7z` and `.rar` files there, and while a download queue is waiting for a file you fetch in your own browser. Nothing from that folder is sent anywhere.

## What the program connects to

- **Nexus Mods**, to search, show and download mods (`nexusmods.com`, its sign-in page `users.nexusmods.com` and its download servers, `nexus-cdn.com`).
- **GitHub**, to check for new versions, update itself when you ask, download mods published there, show the pictures and the text of a mod's own page there (`githubusercontent.com`), and read our list of mods and search the repositories of the authors on it when you open Explore.
- **YouTube**, only for mods whose page has a video: its preview picture (`i.ytimg.com`) when you look at that mod, and the video itself (`youtube-nocookie.com`, YouTube's player without tracking cookies until you play) when you press play. The player keeps no cookies or history after it closes.
- **Catalogs you add yourself**, if you add any.

The Nexus window inside the program uses the WebView2 (Edge) engine that is part of Windows. The Nexus page in it loads whatever Nexus puts on it, as it would in your browser, and the engine itself is Microsoft's, under Microsoft's privacy policy.

Like any website, these services see your IP address and have their own privacy policies.

## Problem reports

A report is a file created on your PC. Nothing is sent by itself: you decide whether to attach it to an issue. It lists your mods, their order, conflicts, the program's log and the folders used by the game, with your Windows user folder replaced by `%USERPROFILE%` and your Windows user name, where it shows elsewhere, by `%USERNAME%`. It never includes your Nexus key. Issues on GitHub are public, so look at the file before attaching it. The button that opens a new issue puts its text in the page's address (program and Soulbrandt versions, the mod you are reporting, and the code of your mod set unless you untick it), so GitHub receives that when the page opens, before you submit.
