# The list of GitHub mods

`index.json` is read by every copy of the Mod Manager when Explore opens. A change here reaches players within minutes, **without a new version
of the program**. Mods on Nexus Mods are not listed here: the program finds them by itself.

Two ways for a mod on GitHub to appear:

1. **One entry, locked to one version.** This is the way for everybody else's mods: an entry in `mods` (format:
   [docs/catalog-index.md](../docs/catalog-index.md)) with the release's `tag` and the `sha256` of its file. The program downloads that release
   and accepts only that exact file. If the author, or somebody who took the account, changes the file, the install is refused. A newer release is
   not offered until it has been checked too and the entry here has its `tag` and `sha256`. An entry without the lock is not listed.
   Open an issue to ask for a mod or for a newer version of one.
2. **Our own account.** `authors` holds only the accounts of who makes this program. A public repository there is listed by itself when it has both:
   - the topic `soulbrandt-mod`, so it is found;
   - a file `soulbrandt-mod.json` at its root, which says that the repository **is a mod** and not a tool, a translation's sources or a copy of
     another project. `{}` is enough; it may give `name`, `description`, `category`, `online`, `asset` and the other fields of an entry.

   What the file leaves out comes from the repository: its name, its "About", the picture and the long text from the README, and the version,
   size and downloads from the latest release. A fork may be a mod too: it needs its own topic and file.

The latest release must have one `.zip`, `.7z` or `.rar` with the mod; when it has more, the mod needs an entry whose `asset` says which one.

Why not every repository with the topic? Anybody can use a topic, and fake copies of Soulbrandt already do. No account but our own is trusted
for what it will publish later.

## Before a version is certified

- The account is the author's own, with a history, and not a copy of somebody else's page.
- That release is downloaded and unpacked in an empty folder, and every file is what it says it is: game files, texts, pictures. No program,
  script or library without a reason we understand.
- An antivirus examines it, and the scripts (`.lua`) are read.
- It is installed with the manager and the game starts with it.
- The licence or the author allows it to be listed.

- The `tag` and the SHA-256 of the file that was examined go in the entry, and nothing else is ever installed from it.

The next release goes through the same list from the start. The manager also examines every file before each install, whoever made it. A mod that
breaks this is taken off the list and stops being offered the next time Explore opens; one that is already installed stays, without updates.
