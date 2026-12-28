# Requirements, "Soulbrandt already has it", and the download queue

The screens in the window are described in "Connecting the screens".
Code: `include/desmm/requirements.hpp`, `requirement_queue.hpp`, `src/core/requirements*.cpp`, `manager_requirements.cpp`,
`requirement_queue.cpp`. Data: `data/requirements_curated.json`, `data/soulbrandt_has.json` (compiled in). Tests:
`tests/test_requirements.cpp`.

## Where requirements come from

| Source | What it is | Used as |
|---|---|---|
| `curated` | `data/requirements_curated.json`, reviewed by us | Required. Wins over the other two (`requires` adds, `not_required` removes) |
| `official` | Nexus GraphQL v2 `legacyMods(ids){modRequirements}`, no key | Required |
| `page` | a link to `demonssouls/mods/<id>` in a sentence of the mod's description that says it is required | Only "the page mentions". Never installed by itself |

Page sentences that are conditional ("if"), negated, a recommendation, a credit or about compatibility give nothing.
Requirements about RPCS3 or a modded PS3 are "not needed". Page text is read only for the one mod the player opens or
installs (never for a whole collection), from the answer the program already fetches. Official answers are asked only for
that mod and the mods it needs (one request per level of the chain) and kept 24 hours in
`<manager>/requirements/cache.json` (names, ids and addresses; no page text). Offline or an error: saved answers, then
curated data; installing is never blocked.

### The GraphQL endpoint (read on 2026-12-23)

* `POST https://api.nexusmods.com/v2/graphql` answered without a key. No rate-limit headers came back.
* Schema: `ModRequirements { nexusRequirements(offset,count): ModRequirementPage{nodes,totalCount}, dlcRequirements,
  modsRequiringThisMod }`; `ModRequirement { id modId gameId modName url notes externalRequirement }`. In the requirement,
  `modId` and `gameId` are strings; on the mod they are numbers. A number that does not exist is simply left out.
* `Mod.legacyModRequirementsEnabled` was `false` for the four Demon's Souls mods asked (179, 184, 72, 134), and their lists
  were empty, although 179's page says mod 8 is required. A Skyrim mod (SkyUI) answered its requirement correctly. So the
  official list works but was unfilled in the Demon's Souls mods looked at.
* https://graphql.nexusmods.com says the API is in development and "may change or be removed without notice", and points to
  the Terms of Service. The API Acceptable Use Policy (help article 114) does not mention GraphQL or v2; its rules on the
  `Application-Name` / `Application-Version` headers and against mass fetching are followed. No separate terms for this
  endpoint were found (only the first 100,000 characters of the documentation page were read).

## "Soulbrandt already has it"

`confirmed` is shown as a fact only when the installed Soulbrandt version is known and at least `since`; otherwise it
becomes `likely`. `likely` is told to the player, who chooses (default: install). Only a `confirmed` entry that covers the
whole mod is skipped as a requirement. `since` is 0.2.2 everywhere: it is the version whose documentation was read, not
necessarily the first one with the feature.

| Mod | What | Covers | Status | Evidence |
|---|---|---|---|---|
| 192 Omni-directional rolling | roll in any direction while locked on | all | confirmed | settings page, Controls (on by default) |
| 1 Remove Depth of Field | depth of field can be turned off | all | confirmed | settings page, Picture > Effects |
| 73 Seamless Skip Into Logos | skip logos and opening movie | all | confirmed | settings page, Game |
| 25 Xbox prompts | Xbox button icons | all | confirmed | docs/138 |
| 47 Nintendo prompts | Nintendo button icons (grey, not SNES colours) | all | confirmed | docs/138 |
| 41 XBOX controller GUI | icons; not the removal of the HUD's square | part | confirmed | docs/138; the mod's page |
| 181 PC MKB icons | icons; not the intro or tendency icon changes | part | confirmed | docs/138; the mod's page |
| 179 Customizable KBM icons | icons; not the optional reticle | part | confirmed | docs/138; the mod's page |
| 30 Xbox prompts + HD font | icons; not the font | part | confirmed | docs/138; the mod's page |
| 45 XBOX prompts + fixes | icons; not the fixes and fonts | part | confirmed | docs/138; the mod's page |
| 46 Spanish HD fonts + Xbox buttons | icons only | part | confirmed | docs/138; the mod's page |
| 53 Hi-Res font + glyphs | icons; not fonts or outline fix | part | confirmed | docs/138; the mod's page |
| 8 Gray outline removal | no visible difference seen in game (menus, HUD, inventory); not blocked | all | likely | our test on 0.2.2; docs/37 |

"docs/..." are Soulbrandt's own documents. Of these, only mod 8 was compared in game by us.

Curated requirements: 179 needs 8 (its page says required), **not needed on Soulbrandt 0.2.2 or later**
(`works_without`): tested in game on 2026-12-23, the Modern reticle variation of 179 works alone, and mod 8 by itself
shows no visible difference. That does not prove Soulbrandt does mod 8's job, and only that variation was tried. From
that version on 8 is neither reported missing nor queued for 179, even if Nexus lists it; the screen shows it as
"Não precisa: testado no Soulbrandt sem ele". On an older or unknown version it is still required. Nothing else: 184's "install the original mod first" is
conditional, 136 and 72 are about compatibility or order, 134 is "the mod you want to use with it".

## The plan

`Manager::plan_requirements(roots, skip)`: `steps` are what to install or turn on, the deepest requirement first and the
chosen mod last; `others` are `installed`, `not_needed`, `mentioned`, `external` and `unavailable` (removed or wrong
number: `notes = "removed"`; another game's mod: `"other_game"`). Cycles are cut (`cycle = true`), duplicates appear once,
`complete = false` when something could not be read. An `unavailable` requirement does not block the install: the screen
should say it before "Instalar tudo". The plan is per mod; the per-file list is the queue's `preview` (below).

`Manager::check_requirements()`: installed Nexus mods that lack a requirement or have one off, from curated data and the
saved answers, with no network call. A mod is known as a Nexus mod by its record, or by Nexus's file name.

CLI: `desmm requirements <number | page | installed folder> [--json] [--pt]`; with no argument, the installed check.
C ABI: `desmm_requirements`.

## The queue (`RequirementQueue`)

* **The unit is a file**, because Nexus's click is per file. A mod with a main file and chosen optional files is one item
  per file, grouped by `mod_id`, each with its own page, name and size. A requirement contributes its main file.
* `preview(plan, how)` says, before starting, how many `files` and `mods` there are (name and size when signed in).
  How many need a manual download (`manual_needed`) is only known as Nexus refuses them, one by one; it is never guessed
  from the account type, and the program does not ask for download links ahead of time to find out.
* One item at a time, in the plan's order. Every item goes through `Manager::install_nexus`, the path of the Install
  button: the API is tried first for every item and every account. Premium accounts and files open for direct download
  finish from a single `run()`.
* Only when Nexus answers `NexusNeedsWebsite` the item becomes `needs_manual_download`. The program opens that file's
  page, once: `https://www.nexusmods.com/demonssouls/mods/<mod>?tab=files&file_id=<file>`. The format is the one Vortex
  uses (`nexusFilePageUrl` in Nexus-Mods/Vortex, `nexus_urls/nexusUrls.ts`, at commit 50655f6); Vortex adds `&nmm=1`,
  which is left out so the page's button saves a file instead of calling another mod manager. It has not been opened in a
  browser by us.
* While an item waits, `poll()` looks at the top level of the Downloads folder (read only) for Nexus's file name (also
  `name (1).zip`) with the exact size (1 KB of slack when Nexus only gave KB). A file counts when two polls see the same
  size and time, no `.part` / `.crdownload` twin exists and no program holds it open for writing. Then it is copied and
  installed; the download is never moved, changed or deleted. Nexus's `files.json` gives no hash, so none is checked.
* A right name with the wrong size is reported (`mismatch_path`), never installed. A matching file that was there before
  the wait is offered (`offered_path`; the page is not opened then). `choose_file` takes only the download's own name (with
  a browser's " (1)") and the right size, since another mod's file can weigh the same; the window says why it refused a file.
  There is no timeout. A "Mod Manager Download" link is taken with `accept_link`.
* A failure stops the queue before the chosen mod; what is done stays. `retry()` or `install_main_anyway()`.
* `pause()` ("continue later") and `cancel()`; the queue is saved in `<manager>/requirements/queue.json` (no keys), so a
  restart goes on. A resumed wait does not open a tab by itself (`reopen_page()`).
* A mod is placed above what it needs in the load order, an optional file above its mod.
* One restore point for the whole operation; the per-item points are removed when they hold no older copy.

State (`to_json(QueueState)`): `step`, `total` (= `files`), `mods`, `done`, `manual_needed`, `needs_website`, `failed`,
`paused`, `finished`, and per item `mod_id`, `mod_name`, `extra`, `label`, `state`, `reason` (`needs_manual_download`),
`file_name`, `size_bytes`, `page_url`, `page_opened`, `offered_path`, `mismatch_path`, `percent`, `step`, `message`,
`hint`, `variants`.

## Collections

"Install" on a pasted collection first asks what its Nexus mods need (`collection_requirements`: the mods it would
fetch are the plan's roots). A mod the collection brings never counts as missing. Nothing extra: it installs at once.
Otherwise `ModalKind::CollectionNeeds` shows the list (approved mockup `09-MOCKUP-colecao-precisa-de-outros.png`):

* "Install all": `install_collection(..., defer_nexus = true)` installs what is not on Nexus and hands the Nexus mods to
  the queue, which fetches what they need first, then puts the collection's order in place.
* "Only the collection": the plain install; for files Nexus refuses, the queue leaves the requirements out.
* Only things the manager cannot install are missing: the list and "Install the collection".

"Only this mod" and "Only the collection" remove the requirements from the queue's steps in `queue_manual_downloads`
(`skip`); the planner's own `skip` only concerns mods Soulbrandt may already cover.

## The Nexus download window

For files the API refuses (free accounts). Premium accounts, and files Nexus serves directly, install with no window.
Approved mockup: `mockup-navegador.png` (owner's folder `desmm-ux/navegador`).

**When it opens.** A single mod's install (the Install button, or one file of a page) or update that gets
`NexusNeedsWebsite`, and the refused files of a collection (`CatalogInstallOutcome::needs_website`), go into the queue
above: requirements first, the chosen mods last. An unfinished queue is merged into the new one
(`queue_manual_downloads`), so clicking Install again resumes a queue whose window was closed. That happens only when several mods
were left (or a collection): with a single one left, closing the window forgets it.

**Updates.** `Manager::nexus_update_request` names the newest file and the installed folder it replaces
(`QueueItem::target`). The update keeps the folder, its place and on/off, is not moved above its requirements, and takes
the same version inside the archive again when the new file still has it. If the player removed the mod meanwhile, the
item is left out. "Update all" adds each refused update to the one queue.

**Collections.** The queue saves the collection with itself (`queue.json`: text, and the load order as the queue last left
it) and stays on disk until the order is applied, so it survives closing the program at any point, including between the
last file and the order. After the last file the queue applies the collection's order and on/off
(`Manager::apply_collection_order`). If the order or on/off of installed mods differs from what the queue left (the player
changed it), nothing is overwritten and the program says so: "open the collection again to apply it". Mods added or removed
meanwhile do not count as changes. A newer collection replaces a pending one. A change made in the seconds while one file
is being installed is not detected.

**What it does.** Header (what to do, the items and their states), Back / Reload, the address line with the real host,
Nexus's page, "Open in my browser" and "Close" (Circle / B, Esc). It goes to each waiting file's page, receives the file into
`<manager>/nexus-downloads` under the server's name (Content-Disposition, else the address; folders and forbidden
characters removed), checks name and size against `files.json`, hands it to the queue's normal install, deletes its
copy and opens the next. It closes itself after the last file. Closing it keeps the queue and what is installed. A file
with another name or size is not installed and the header says which file came and which was expected.

**What it never does.** No click, script, scroll, hiding, restyling, highlighting, ad blocking, timer handling or request
interception on the page. Only native events: navigation, source change, content loading, new window, download, process
failure, permission request (always denied), leaving focus, external scheme. Host objects, web messages and developer
tools are off. Cookies, passwords and page contents are never read. The log gets scheme, host, path and file id only.

**Addresses.** The page may only be `https` on `nexusmods.com` or a subdomain (sign-in is `users.nexusmods.com`, email or
username, password and authenticator code; there is no third-party sign-in). `nexus-cdn.com` may be navigated to only to
become a download; if it renders a page instead, it is stopped and the file's page is shown again. Other addresses and
pop-ups go to the default browser on a click and are otherwise dropped. A "Mod Manager Download" (`nxm:`) link clicked
inside the window is used for the file being waited for and never starts another program; the `nxm` registry handler is
not touched. Downloads from other sites are cancelled.

**Sign-in state** is read from the address only. If signing in leaves the player on another Nexus page, the window goes
back to the file's page once.

**Profile and sign-out.** The browser profile is `<manager>/nexus-browser`, separate from Edge. "Sign out"
(`Manager::nexus_sign_out`, so also the CLI and the C ABI) deletes it; the program closes the window first. If the closing
browser still holds files after about five seconds, `nexus-browser.clear` marks it and the window does not open with that
profile until it could be deleted. A profile that is a link is removed as a link only.

**When the window refuses to start** (the normal browser is used; `ui/nexus_window_guard`):
* any environment variable whose name starts with `WEBVIEW2_`;
* a WebView2 policy override for this program, its AppUserModelID or `*`, under
  `Software\Policies\Microsoft\Edge\WebView2\{BrowserExecutableFolder, AdditionalBrowserArguments, ReleaseChannels,
  ReleaseChannelPreference, ChannelSearchKind, UserDataFolder}` (HKLM and HKCU), or the old `LoaderOverride` key. A company
  policy set for `*` therefore also turns the window off;
* a registered runtime whose `msedgewebview2.exe` is not signed by Microsoft, or a started browser process that is not
  (checked before any page is asked for);
* a profile folder (or its `EBWebView` folder) that is a link or junction.

The log gets the reason's name, never a value.

**The Nexus key.** It is sent only in the `apikey` header of API requests, and such a request never follows a redirect.
The log and the report replace the stored key and the account's name with `***` and drop the query of every address
(download keys, signed links); errors carry addresses without their query. Cookies are never read. Tests in
`tests/test_safety.cpp`. Limits: no check proves a file harmless, and a program already running as the same Windows user
can read what the player can, the DPAPI-protected key included.

**Fallback.** No WebView2 SDK at build time, no runtime, a browser that does not start or stops, or a page that cannot
be reached (network level; an HTTP error page is left as the page): the window is not used, the file's page opens in the
default browser, the existing "download it on the website" message is shown, and the queue watches Downloads. The
runtime is never bundled or installed.

**Code.** `ui/nexus_window_logic` (rules), `ui/nexus_window.hpp` (interface), `ui/nexus_flow` (flow),
`ui/nexus_chrome` and `ui/nexus_window_win32` (window), `ui/app_nexus_window.cpp` (the program's side). Snapshots:
`desmm-ui --snapshot x.png --screen nexus-window-signin|waiting|downloading|next [--lang en] [--size WxH] [--scale N]`.
SDK: `cmake/WebView2Pins.cmake`. Strings: `nxw.*` in `assets/lang`.

**Departures from the mockup.** The title bar is the Windows one (dark), not drawn. Extra states the mockup does not
show: "Installing", a wrong or interrupted file (second line in amber), a failed row. More than five items show four rows
and "and N more". The last-file sentence also appears when only one file is queued.

## Connecting the screens

The requirement screens are built (`src/ui/views_requirements.cpp`, `src/ui/app_requirements.cpp`) on these steps. Not built:
the question before installing a collection (step 7).

1. The backend keeps one `RequirementQueue` (`CoreBackend::manual_queue`) with no `open_page`: the window, or its
   fallback, opens the pages. Run `run`, `poll`, `retry`... on the install worker, never on the UI thread; `state()`,
   `pause()` and `cancel()` are safe from any thread.
2. Opening a mod in Explore: `plan_requirements({id})` on a worker; show "Precisa de" from `steps` and `others`, and the
   "Soulbrandt já tem" badge from `soulbrandt_covers(RequirementData::builtin(), id, version)`.
3. Install with a plan of more than one file or requirement: `preview(plan, {only_main, request})` for the modal, then
   `start` with the same `NexusInstallRequest` the button builds today, then `run`.
4. A single mod uses the same waiting state: done, see "The Nexus download window".
5. An nxm link: try `queue.accept_link(link)` first; `false` means it is not for the queue (or the queue is busy
   installing: keep the link and try again), otherwise the present `install_nexus_link`.
6. Library: a warning from `check_requirements()`, with "Instalar o que falta" = plan and queue for that mod id.
7. A collection: `plan_requirements(<its nexus ids>)` before installing it.

## Strings

`{n}`, `{m}`, `{mod}`, `{file}`, `{size}` are filled in. The website texts appear only when `needs_website` is true.

| Key | PT-BR | EN |
|---|---|---|
| req.title | Este mod precisa de outros | This mod needs others |
| req.order | O Mod Manager baixa e instala um de cada vez, nesta ordem. | The Mod Manager downloads and installs one at a time, in this order. |
| req.files | {m} arquivos no total | {m} files in total |
| req.chosen | o que você escolheu | the one you chose |
| req.installed | Já instalado | Already installed |
| req.enable | Vai ser ligado | Will be turned on |
| req.not_needed | Não precisa: o Soulbrandt já tem | Not needed: Soulbrandt already has it |
| req.not_needed_ps3 | Não precisa no Soulbrandt | Not needed with Soulbrandt |
| req.likely | O Soulbrandt talvez já faça isso. Você escolhe se quer instalar. | Soulbrandt may already do this. You choose whether to install it. |
| req.mentioned | A página do mod cita este. Ele não é instalado sozinho. | The mod's page mentions this one. It is not installed by itself. |
| req.external | De fora do Nexus: veja no site do autor | From outside Nexus: see the author's site |
| req.removed | Não existe mais no Nexus | No longer on Nexus |
| req.other_game | É de outro jogo | It belongs to another game |
| req.incomplete | Não deu para consultar o Nexus. A lista pode estar incompleta. | Nexus could not be asked. The list may be incomplete. |
| req.install_all | Instalar tudo | Install all |
| req.only_this | Só este mod | Only this mod |
| req.cancel | Cancelar | Cancel |
| queue.title | Instalando {m} arquivos | Installing {m} files |
| queue.progress | {n} de {m} | {n} of {m} |
| queue.installed | Instalado | Installed |
| queue.background | Deixar em segundo plano | Keep in the background |
| queue.keep_using | Você pode continuar usando o Mod Manager enquanto isso. | You can keep using the Mod Manager meanwhile. |
| queue.manual_title | Este aqui precisa ser baixado na mão | This one has to be downloaded by hand |
| queue.manual | O Nexus não entrega este arquivo direto para a sua conta. Abri a página dele ({mod}): baixe {file} ({size}) e o resto é com o Mod Manager. | Nexus does not hand this file straight to your account. I opened its page ({mod}): download {file} ({size}) and the Mod Manager does the rest. |
| queue.manual_not_opened | O navegador não abriu. Copie o endereço abaixo e baixe {file} ({size}). | The browser did not open. Copy the address below and download {file} ({size}). |
| queue.reopen | Abrir a página de novo | Open the page again |
| queue.copy | Copiar o endereço | Copy the address |
| queue.choose | Escolher o arquivo | Choose the file |
| queue.later | Fechar | Close |
| queue.waiting | Esperando o arquivo aparecer em Downloads. | Waiting for the file to show up in Downloads. |
| queue.offered | Este arquivo já está em Downloads. Usar ele? | This file is already in Downloads. Use it? |
| queue.use_it | Usar este arquivo | Use this file |
| queue.mismatch | O arquivo em Downloads tem outro tamanho. Ele não foi instalado. | The file in Downloads has a different size. It was not installed. |
| queue.failed | Não deu para instalar {mod}. O que já foi instalado ficou. | {mod} could not be installed. What was installed stays. |
| queue.retry | Tentar de novo | Try again |
| queue.anyway | Instalar o mod principal mesmo assim | Install the main mod anyway |
| lib.missing | Falta um mod para este funcionar | A mod this one needs is missing |
| lib.missing_one | Ele precisa do {mod}, que não está instalado. | It needs {mod}, which is not installed. |
| lib.off | Ele precisa do {mod}, que está desligado. | It needs {mod}, which is turned off. |
| lib.install_missing | Instalar o que falta | Install what is missing |
| sb.badge | Soulbrandt já tem | Soulbrandt has it |
| sb.title | O Soulbrandt já cuida disso | Soulbrandt already takes care of this |
| sb.part | O Soulbrandt já tem parte disso | Soulbrandt already has part of this |
| sb.likely | O Soulbrandt talvez já cuide disso | Soulbrandt may already take care of this |
| sb.anyway | Instalar mesmo assim | Install anyway |

The reason under each badge comes from the data (`covered_pt`, `covered_en`). The text of the older mockup that tells a
non-Premium player up front about one confirmation per mod must not be used: whether a page is needed is known only item
by item.

## Not verified

* No real Nexus download, key or browser was used; `files.json`'s shape is still the unverified one of `docs/nexus.md`.
* The file page address in a real browser, and the name the browser gives the saved file (assumed: `files.json`'s
  `file_name`). If the names differ, "Choose the file" refuses the file too (there is no hash to tell it apart).
* How a given browser writes a partial download (the `.part` / `.crdownload` and open-for-writing checks come from
  knowledge of Firefox, Chrome and Edge, tested only with stand-ins).
* **The window with a free account has not been tried.** The prototype was used with a Premium account only (page load,
  sign-in with the authenticator, two downloads in a row). What a free account is shown, and whether its "Slow download"
  download arrives in WebView2 the same way, is unknown.
* The host Nexus serves a free download from (assumed `nexusmods.com` or `nexus-cdn.com`; another host would be
  dropped or cancelled and logged, and "Open in my browser" still works), and that the served name is `files.json`'s
  `file_name`.
* The window was run for real only off screen against a page on 127.0.0.1. Its look on screen, keyboard order between
  the buttons and the page, moving it between monitors with different scaling, and a screen reader were not tried.
* The refusals were tested with stand-ins (a fake registry, a process variable, an unsigned file, a junction); a real
  machine policy or a tampered runtime was not set up. A real 3xx from Nexus was not seen.
* A `*` or per-program override added between the check and the browser's start is not seen.
