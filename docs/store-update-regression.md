# Store update state regression
- Verify the Game Manager's homebrew list and the main-menu update count agree. After a successful detail-page update, returning to the update list must remove that row without leaving Game Manager.
- A port with structured Switch homebrew metadata must not route through the generic PC download dialog. A newer port record without a valid torrent must not be counted as an actionable update.
- Use the NRO's own version for manually installed homebrew. Never overwrite another root launcher as part of an nx-hbmenu update.
- For a matched, pinned DBIPatcher release, test an existing DBI in a non-default folder. A duplicate installation or corrupt Simplified Chinese translation must stop the update without replacing the program. The successful update must preserve configuration and locations.

Run the existing port and homebrew suites. The additional fixture binaries
under `pctest/` use these arguments:

- `test_homebrew_library_status`: no arguments; optionally pass a catalog JSON.
- `test_homebrew_hbmenu`: temp fixture directory (with `cache/repo.json` and
  `cache/homebrew.json`), sphaira NRO, nx-hbmenu 3.6.1 NRO.
- `test_homebrew_dbi_public`: empty temp directory, official 921 artifacts directory
  (`DBI.nro` and `translation.bin` named by the test), 898 fixture directory
  (`old-DBI.nro`, `old-translation.bin`, `switch-repo.json`), and the public homebrew catalog JSON.

No downloaded binaries, console configuration, or private catalogs belong in a commit.
