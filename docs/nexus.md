# Nexus Mods

What the manager does with Nexus Mods, what each source says (with the address it was read at, on 2026-11-24 and 2026-11-25),
and what is still unverified. Code: `include/desmm/nexus.hpp`, `src/core/nexus*.cpp`, `src/core/manager_nexus.cpp`,
`src/ui/app_nexus.cpp`. Tests: `tests/test_nexus.cpp`, `tests/test_nexus_ui.cpp`, and section 18 to 25 of `tools/ui_e2e.py`.

## In one page

| Question | Answer | Where it comes from |
|---|---|---|
| Does Demon's Souls (PS3) have a Nexus game? | Yes. Domain name **`demonssouls`**, game id 2952, 147 published mods on 2026-11-25. Mod pages are `https://www.nexusmods.com/demonssouls/mods/<id>`. | An anonymous v3 search (`filters.games = ["demonssouls"]`) answered `"domain_name":"demonssouls","name":"Demon's Souls"` and `total_count: 147`; the same address appears in web search results for mod pages |
| Is there a full listing / search API? | **v3** `POST /v3/mods/search` (name text, game filter, sort by new / updated / endorsements / downloads, page or cursor paging, up to 100 per page). v1 has no search: only 10 latest added, 10 latest updated, 10 trending and an "updated in the last day / week / month" list. | OpenAPI of v3 and Swagger of v1 (below) |
| Is a key needed to browse? | No for v3 search and v3 mod details ("A credential is optional"). Yes for everything in v1 (files list, download links, validate). | Same |
| Free or Premium downloads? | Premium accounts, files with *direct download* turned on, and official files get their links from the API. Everyone else must pass the `key` and `expires` the website puts in the `nxm://` link of its "Mod Manager Download" button: missing gives 403, invalid 400, expired 410. Links expire after four hours. | v3 OpenAPI `getModFileVersionDownloadLink` and v1 Swagger `download_link.json` |
| Does Demon's Souls show the "Mod Manager Download" button? | **Not verified: Nexus's site refuses automated reads (HTTP 403).** The evidence points to "no, not today": the v3 search filter `supports_mod_managers: true` returns **0 of 147** Demon's Souls mods (`false` returns 147), and the two most downloaded mods report `supports_vortex: false`. The program handles the button's `nxm://` link anyway, and falls back to "Open the page" plus Install from computer when a mod does not offer it. | The anonymous searches described in "What was read and how" |
| Rate limits | 20,000 requests a day, then 500 an hour (help article); the v1 Swagger text still says 2,500 a day and 100 an hour. The client reads the `X-RL-*` headers and obeys whatever they say. | below |
| Required headers | `Application-Name` (constant, `Demons Souls Mod Manager`) and `Application-Version` on every request; a User-Agent naming the program. | API Acceptable Use Policy and the v3 spec |
| Integrity | Nexus publishes the **size** of a file, not a checksum, so the program checks the size, records the SHA-256 it computes itself, and says so in the panel. | below |

## What was read and how

I could not get a key and never asked for one. Everything below is public documentation, read with a plain web fetch.

* **Rate limits, help article 105** (https://help.nexusmods.com/article/105-api-rate-limits): "20,000 requests per 24-hour
  period"; after that "500 requests per hour". The daily quota resets at 00:00 GMT and the hourly one at the top of each
  hour. The article names no headers and no status code. It says Vortex uses 3 requests per mod download.
* **API Acceptable Use Policy, article 114** (https://help.nexusmods.com/article/114-api-acceptable-use-policy), already
  summarised in `C:\Projetos\boletaria\docs\modding\nexus-registration-draft.md`: send `Application-Name` and
  `Application-Version`; personal keys only in testing builds; never store users' keys on a server; never call the API unless
  the user started the action; no bulk fetching or rehosting; a public build must be registered first (that gives an SSO slug).
* **Terms of Service, article 18** (https://help.nexusmods.com/article/18-terms-of-service). The fetch tool summarised the page
  instead of copying it, so the clause numbers are as it reported them and should be read once by a person: section 10 says
  using the Nexus Mods API or the site to download or record data "in a manner that significantly exceeds normal and expected
  usage is prohibited without our express permission", and that downloads are for personal use only; section 11 forbids bots,
  scrapers and other automated devices for accessing or copying the site or its data, and AI training; section 1 names
  Vortex and the Nexus Mods App as applications the terms cover. Nothing in it speaks about third-party mod managers by
  name. The manager follows it by calling the API only when the player asks for something and by never copying Nexus data.
* **API v3 OpenAPI** (https://api.nexusmods.com/openapi.yaml, `info.version 3.0.0`, rendered at https://api-docs.nexusmods.com):
  * `POST /v3/mods/search`: body `{query, filters{games[], adult, supports_mod_managers, created_at, updated_at, ...}, sort{field,
    direction}, pagination{type: page|cursor, page, page_size<=100}}`; answer `{data:{mods:[...]}, meta:{page, page_size,
    total_count, type}}`. Each mod: `game_scoped_id`, `name`, `summary`, `version`, `author{name}`, `category{name}`,
    `thumbnail_url`, `endorsements`, `downloads`, `file_size_kilobytes`, `created_at`, `updated_at`, `adult`,
    `supports_vortex`. "A credential is optional."
  * `GET /v3/games/{game_domain}/mods/{game_scoped_id}`: mod page data (description as BBCode, gallery, stats,
    `main_file_version.supports_mod_managers`). "A credential is optional."
  * `GET /v3/games/{game_domain}/mod-file-versions/{id}/download-link` with `key`, `expires` and the
    `Application-Name` / `Application-Version` headers "recorded against the download". Premium, direct-download files and
    official files are always eligible; others need the pair. 403, 400 and 410 as in the table above. Marked *Experimental*.
  * Authentication is the `apikey` header (a key from https://www.nexusmods.com/settings/api-keys) or a Bearer JWT. The spec
    says nothing about rate limits or the `X-RL-*` headers, and most v3 endpoints are marked Experimental (may change).
  * Deprecation policy: 90 days for stable endpoints, 10 days for beta ones.
* **API v1 Swagger** (https://app.swaggerhub.com/apis-docs/NexusMods/nexus-mods_public_api_params_in_form_data/1.0, read through
  its JSON at https://api.swaggerhub.com/apis/NexusMods/nexus-mods_public_api_params_in_form_data/1.0): endpoints
  `users/validate.json`, `games/{game}/mods/{id}.json`, `.../files.json` (optional `category` filter), `.../files/{id}/download_link.json`
  (`key`, `expires`), `.../mods/updated.json?period=1d|1w|1m`, `latest_added`, `latest_updated`, `trending`, `md5_search`,
  tracked mods, endorsements. Rate-limit text: "2,500 requests within 24 hours ... then 100 requests per hour"; headers
  `X-RL-Hourly-Limit`, `X-RL-Hourly-Remaining`, `X-RL-Hourly-Reset`, `X-RL-Daily-Limit`, `X-RL-Daily-Remaining`,
  `X-RL-Daily-Reset`; HTTP **429** when a limit is hit (the headers say which one); nginx also answers 429 above 30
  requests a second; `/v1/users/validate.json` does not count towards the hourly limit; a user agent naming the application is
  expected. The Swagger carries **no response schemas** (see "Unverified").
* **OAuth 2.0 guide** (https://modding.wiki/en/api/oauth2-guide, pointed out by Nexus support in 2026-12; the older WebSocket SSO is
  retired): `https://users.nexusmods.com/oauth/authorize`, `/oauth/token`, `/oauth/revoke`; public programs use PKCE (S256) and no
  client secret; the access token is a JWT with the account name and the membership roles; v1, v2 and v3 take it as
  `Authorization: Bearer`. The client id comes from Nexus when it registers the application.
* **nxm links** (Vortex's own parser, https://github.com/Nexus-Mods/Vortex, `NXMUrl.ts`): `nxm://<game>/mods/<id>/files/<id>?key=...&expires=...&user_id=...`
  (collections use `/collections/<slug>/revisions/<n>`, OAuth and Premium links use other hosts; this program handles only the mod-file form).
* **Anonymous requests made while researching** (disclosed, and deliberately few): Nexus's site pages answered HTTP 403 to any
  non-browser client, so to find the game domain and to learn whether the button exists I sent **three `POST /v3/mods/search`
  requests with no key at all**, carrying the headers the policy asks for (`Application-Name: Demons Souls Mod Manager`,
  `Application-Version: 0.4.0-research`). They asked for the first page (2 mods, then 1 mod twice) of the Demon's Souls game, plain, with
  `supports_mod_managers` true and false. No authenticated call was made and no key was typed anywhere. The answers are not stored
  in the repository: the test fixtures are made up.

## What the manager calls

Only when the player did something that needs it (opening Explore, pressing Install, pressing "Check for updates", pressing
"Link to the Nexus page", pressing Sign in). Nothing runs at startup apart from reading whether a key is saved on disk.

| Player action | Calls | Key |
|---|---|---|
| Open Explore | `POST /v3/mods/search` (20 mods), then one `GET` per picture on Nexus's image servers (cached 30 days); a short `GET /v1/users/validate.json` when a key is saved (does not count towards the hourly limit) | validate only |
| Change sort or press Enter in the search box | `POST /v3/mods/search` again (the typed text is sent only from 2 letters up, as the API requires) | no |
| Pick a mod | `GET /v3/games/demonssouls/mods/<id>` (page text and the picture) and `GET /v1/games/demonssouls/mods/<id>/files.json` (files, sizes, update chain) | files only |
| Install | `files.json` (cached), then per file `GET .../files/<id>/download_link.json`, then the file from the CDN | link only; the CDN never sees it |
| nxm link arrives | `files.json`, `GET /v3/.../mods/<id>`, `download_link.json?key=...&expires=...`, the file | link only |
| Check for updates | one `files.json` per installed Nexus mod | yes |
| Link a mod to its page | `files.json` | yes |

Adult mods are always excluded from the search (`filters.adult = "exclude"`): this program is not an adult-content browser.
Answers are cached on disk for 30 minutes (search, page, files); pictures for 30 days. When Nexus cannot be reached the saved
copy is shown and marked as such.

### The Nexus window: account first, then the mod

The API key opens no session on the website, so a free player also signs in there once. The first time (no `signed-in` mark in the
window's own browser folder) the window opens `https://users.nexusmods.com/auth/sign_in?redirect_url=<the mod's page>` and goes to the
mod's page when the player leaves the sign-in. Whether Nexus honours `redirect_url` is **not verified**; the window goes there by itself
either way. If the session ends later, the site asks for it on the click and the window's text follows. The program never reads the
window's cookies or runs anything in its page (`safety_no_source_reads_cookies`).

With a controller, the left stick moves the real pointer over the window, the confirm button is one mouse click and the right stick the
wheel, only while the window is in front. The player aims and clicks: the program never presses "Slow download" by itself.

`GET` for the files list and the download links uses **v1**, not v3, on purpose: the file id in an `nxm://` link is the v1 file
id, v1 documents the `key`/`expires` pair for it, and v3's `mod-file-versions/{game_scoped_id}` uses an id space that the
documentation does not tie to the link's file id. Browsing uses v3 because only v3 has a search and does not need a key.

### Rate limits and being polite

`NexusClient` (`src/core/nexus.cpp`) reads `X-RL-Hourly/Daily-Limit/Remaining/Reset` from every answer. It
* keeps at least 120 ms between two requests (Nexus's front end refuses more than 30 a second);
* refuses non-essential calls (browsing, update checks) when fewer than 5 requests remain in the hour or the day, serving the saved copy or a plain message, but still allows a download the player asked for;
* on a 429 waits the time Nexus gave (the hourly reset) when it is 5 seconds or less and tries once more, and otherwise reports "try again in about N minutes" without retrying;
* stops sending anything until the hourly reset when `Remaining` is 0, and forgets what it knew about the hour once the reset time has passed (so it cannot deadlock itself).

The two limits in the sources disagree (20,000 and 500 against 2,500 and 100); because the client obeys the headers it works with either.

### Free and Premium

1. The program always tries the API first. That covers Premium accounts and files the author opened for direct download.
2. If Nexus answers 403 without a key (a free account), the window says what is going on and offers **Open the page**. If the
   page has the "Mod Manager Download" button (`supports_vortex` true on the card) it also offers **Use this program for
   Nexus links** and then waits: when the player clicks the button, the browser starts `desmm-ui.exe --nxm-link nxm://...`, a second copy hands
   the link to the running window through a mailbox (`<settings folder>\nxm-inbox`, signalled with a named event), and the window
   installs that one file with the normal progress bar, using the link's `key` and `expires`. A link that arrives when the
   window is not waiting for it (another run, another mod, any web page) is described first and installs only on "yes". If the page has no such button
   (what the search shows for every Demon's Souls mod today) the window says so and offers **Install from computer**, and after
   that **Link to the Nexus page**, so updates still work.
3. The nxm handler is written **only when the player presses "Use this program for Nexus links"**, only under
   `HKEY_CURRENT_USER\Software\Classes\nxm` (no administrator rights, only this Windows user) and the same panel removes it
   (only when the registered command is this program's; another manager's handler is never touched). Tests and the
   end-to-end check use their own registry path (`--nxm-root`).

### Where the key lives

The personal key is pasted by the player in **Entrar no Nexus** (a password field) and checked with `GET /v1/users/validate.json`
before it is kept. It is stored in `<data>\mods-manager\nexus.key`, encrypted with Windows DPAPI for the current user (`CryptProtectData`,
with an application-specific entropy string), so another Windows user or another PC reading the file gets nothing. It goes
nowhere except the `apikey` request header of Nexus API calls: not into logs (the log says only "signed in to Nexus"), not into
`state.json`, not into the cache (cache file names are hashes of the URL and body, never of the key), not into snapshots (the
window's state holds no key; the snapshot fixtures use a made-up account), not into the problem report. Signing out deletes the
file and the saved answers. Never stored on a server: there is no server.

The window says it plainly: "Versão de teste: use a sua chave pessoal do Nexus. O login pelo site chega quando o Nexus aprovar o programa."

The sign-in through the website (`nexus_oauth.hpp`) is built and is **off**: it turns on with the client id that Nexus issues
(`kNexusClientId` in `sources.hpp`). How it works:
* a listener opens on `127.0.0.1:47823` only while the player is signing in, and nobody else may share the port;
* the player's own browser opens the Nexus page with a random `state` and the hash of a random secret (PKCE);
* only `GET /callback` with our `Host` and that exact `state` counts; the code in it is useless without the secret, which goes only
  to `/oauth/token`, over https and without following redirects;
* the session is kept in `<data>\mods-manager\nexus.session`, encrypted like the key, and renewed once at a time; signing out deletes
  it and revokes it at Nexus. It replaces the personal key: the window then has one button and asks for no key.

It was tested from end to end against a stand-in (`tests/test_nexus_oauth.cpp`), **never against the real server**: the guide's
example id (`public_test`) is refused by `/oauth/token` with `invalid_client` (checked 2027-01-01).

### Integrity

The v1 file list gives `size_in_bytes` and no hash; the v3 file version has `manifest_url` (paths, sizes and hashes of the *files
inside* the archive) but no hash of the archive itself. So a Nexus download is checked this way:
1. the size from the files list must equal the size the server sends (a mismatch stops before anything is installed);
2. the SHA-256 is computed locally and recorded (`archive_sha256`), which is what makes later "switch version" offline and exact;
3. the panel says "só o tamanho (o Nexus não publica um código de verificação)", and Nexus downloads are therefore not asked
   "go on without a checksum?" every time, unlike a GitHub release without a digest.
Verifying the extracted files against `manifest_url` is possible later.

## Unverified (needs the owner's key, or Nexus)

* The **response shapes of the v1 endpoints** (the Swagger has none): `users/validate.json`, `files.json`
  (`file_id`, `category_name`, `size_in_bytes`, `file_name`, `file_updates`, ...), `download_link.json` (`[{name, short_name, URI}]`)
  were written from the long-standing public clients (for example the `modde-sources` crate and Vortex) and parsed leniently.
  A first run with a real key is the real test.
* Whether the API gives a **Premium** account a download link for a file whose page has no mod-manager button.
* Whether the "Mod Manager Download" button exists on any Demon's Souls page (evidence says no; the site could not be read).
* The sign-in through the website against Nexus's server (no client id yet).
* Whether Nexus is fine with `Application-Name: Demons Souls Mod Manager` before registration (it is what the policy asks for; the
  registration still has to be requested, see the draft in the BOLETARIA repository).

## What changes when Nexus registers the application

1. Put the client id in `kNexusClientId` (`include/desmm/sources.hpp`). The window shows "Entrar pelo site do Nexus" and no longer asks
   for a key; a key that is already saved goes on working until the player signs in again.
2. Sign in once with a real account, with and without Premium, and sign out.
3. Update the sign-in part of both READMEs and both PRIVACY files (a session instead of a key, and `users.nexusmods.com`).
