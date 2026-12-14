# Stage one Switch update for hacBrewPackLZ

This feature targets locally authorized update packages. A normal TorrentShopNX download or installation does not change. The optional handoff downloads the package **without installing it** and does not change the installed game, even when the other app is absent.

1. Open the release's file selection view. Select exactly one NSP/NSZ update with the release's matching game ID and a nonzero numeric version. The action is intentionally unavailable for a base package, DLC, unlabelled versions, or a mixed selection.
2. Select **Stage for hacBrewPackLZ**. This saves the verified-length payload to the SD card and creates a pending handoff when complete. Bracket tags are eligibility hints, not proof of what the package contains.
3. In **Downloads**, select **Open hacBrewPackLZ** on the completed item. It only starts a compatible receiver at the standard `sdmc:/switch/hacbrewpacklz.nro` path when the loader supports switching applications and other downloads will not be interrupted. Otherwise open a compatible hacBrewPackLZ manually and review the pending handoff.
4. The receiver must independently verify the actual package, match the installed application and version, and ask before applying any change. A staged patch is not an indication the update was applied. If the receiver cannot accept it, the staged payload remains available.

No code is shared with the receiver; the interface is a file format:

- Inbox: `sdmc:/switch/hbp-update-inbox/<token>/`, where `<token>` is 32 lowercase hexadecimal characters.
- The payload is named `update.nsp` or `update.nsz`. `request.txt` is the ready marker, published by renaming a temporary manifest after the payload has been closed and hashed.
- The manifest is exactly six ASCII LF-terminated lines: `HBP-UPDATE-1`, base application ID (16 lowercase hexadecimal characters), decimal update version, decimal byte size, payload basename, and SHA-256 of the payload (64 lowercase hexadecimal characters).
- Next-load receives `--hbp-update <token>` after the program argument; it never receives a caller-chosen executable or path.
- A SHA-256 check protects the transfer from corruption, not supplier authenticity. The receiver still has to reject packages that are not a compatible, newer patch for the intended title.

Host protocol test:

```sh
clang++ -std=c++17 -Wall -Wextra -Werror pctest/test_hbp_update_handoff.cpp \
  source/utils/hash_utils.cpp -o /tmp/test-hbp-handoff
/tmp/test-hbp-handoff "$(mktemp -d)"
```

Switch test (requires compatible builds of both apps): test one authorized installed title, confirm that staging does not affect launch, complete handoff, review before applying, then check version and launch. Also test cancellation, no receiver, a mismatched package, insufficient space, and the ordinary install route.
