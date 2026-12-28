# Catalog index format (schema 1)

A catalog is a static `index.json`, fetched over HTTPS (or read from a file on the player's PC). It only points at the
authors' pages and files; it never carries a file. Downloads come from the author's GitHub release and are checked
with SHA-256. `tests/fixtures/catalog/index.json` is a complete example (made-up mods).

```
{ "schema": 1, "name": "...", "mods": [ <entry> ... ], "collections": [ <collection> ... ] }
```

Entry: `id` (`[a-z0-9._-]`, unique), `name`, `author`, `description` ({"pt-BR","en"} or a string), `category`
(language | visual | fixes | gameplay | other), `homepage` and `thumbnail` (https only), `version`, `size`, `downloads`,
`updated`, `created`, `online` (look | gameplay | unknown: shown before install; the real answer is computed from the
files after), `badge`, `changelog`, `requires` (ids, installed first in the same operation), `conflicts` (ids of mods that get in the way of this one: the player is warned and keeps both or one of them), `contains` (ids this mod already has inside: the same warning, and this one is put higher in the order), `same_as_nexus` (the number of this same mod's Nexus page: Install on that page uses this entry, which needs no account), `soon`, `hidden`,
`source`, `variants`.

Sources: `{"kind":"github","repo":"owner/name","asset":"Mod-*.zip","tag":"v1.0","sha256":"..."}` (the asset may use `*` and `?`; `tag` and
`sha256` lock the entry to one approved file: anything else is refused (`mod.not_approved`) and updates follow the entry, not the author's latest
release. In our own list they are required for every account outside `authors`; with variants, each one carries its own `sha256`);
`{"kind":"nexus","game":"demonssouls","mod_id":N,"file_ids":[...]}` (installs through the Nexus client when the player is signed in
to Nexus, see `docs/nexus.md`; the first of `file_ids`, or the variant's `file_id`, is the file, `optional` variants are extras;
the Nexus mods the Explore tab finds by itself are not listed in any index); `{"kind":"generated","generator":"ptbr","repo":"...","asset":"..."}` (files built on the player's
PC; the generator, the program it runs and the one repository it may download from are fixed in the manager, so an index
cannot make it run anything); no source = a listing that links to the author's page.

Variants: `{"id","label","description","asset","sha256","file_id","size","recommended","optional"}`. Variants without `optional`
are exclusive choices; `optional` ones are extras, each installed as its own folder just above the mod.

Collections: `{"id","name","author","description","items":[{"id","version","variant","extras","options","on"}]}` in load
order. Entries that fail validation are skipped with a warning; one bad entry never hides the rest.

The official list is `catalog/index.json` of this repository, read when Explore opens (at most a few minutes old). It goes first, so it can also
correct the entries the program carries (the PT-BR translation and the stamina mod). Its `authors` are our own GitHub accounts, whose repositories with the topic
`soulbrandt-mod` and a `soulbrandt-mod.json` file are listed by themselves; `authors` in any other catalog is ignored. See [catalog/README.md](../catalog/README.md).

More catalogs may be configured (`<data>\mods-manager\catalogs.json`, edited in Explore > Catalogs); the first entry
with an id wins. A failed fetch falls back to the last good
copy (`cache\catalog`), marked as a saved copy.

# Collections

Share file: JSON (`"format":"desmm-collection"`). Short code: `DES-XXXX-...`, Crockford base32 of
`[1][raw deflate of the list][CRC-16]`; made only when it fits in 520 characters. A catalog mod travels by id and
version, a file mod by name and link. No server is involved.
