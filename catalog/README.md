# The list of GitHub mods

`index.json` is read by every copy of the Mod Manager when Explore opens. A change here reaches players within minutes, **without a new version
of the program**. Mods on Nexus Mods are not listed here: the program finds them by itself.

Two ways for a mod on GitHub to appear:

1. **Trusted author.** Accounts in `authors` need nothing else from us. A public repository of theirs is listed by itself when it has both:
   - the topic `soulbrandt-mod`, so it is found;
   - a file `soulbrandt-mod.json` at its root, which says that the repository **is a mod** and not a tool, a translation's sources or a copy of
     another project. `{}` is enough; it may give `name`, `description`, `category`, `online`, `asset` and the other fields of an entry.

   What the file leaves out comes from the repository: its name, its "About", the picture and the long text from the README, and the version,
   size and downloads from the latest release. A fork may be a mod too: it needs its own topic and file.
2. **One entry.** Anything else is one entry in `mods` (format: [docs/catalog-index.md](../docs/catalog-index.md)). Open an issue to ask for it.

The latest release must have one `.zip`, `.7z` or `.rar` with the mod; when it has more, the mod needs an entry whose `asset` says which one.

Why not every repository with the topic? Anybody can use a topic, and fake copies of Soulbrandt already do. Only people we know are listed by themselves.

## Before an author or a mod is certified

- The account is the author's own, with a history, and not a copy of somebody else's page.
- The latest release is downloaded and unpacked in an empty folder, and every file is what it says it is: game files, texts, pictures. No program,
  script or library without a reason we understand.
- An antivirus examines it, and the scripts (`.lua`) are read.
- It is installed with the manager and the game starts with it.
- The licence or the author allows it to be listed.

Certifying an author trusts their next releases too; the manager still examines every file before each install. An account that breaks this is
taken off the list, and its mods stop being offered the next time Explore opens.
