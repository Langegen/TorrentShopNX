# Stage one Switch update for hacBrewPackLZ

This feature targets locally authorized update packages. A normal TorrentShopNX download or installation does not change. The optional handoff downloads the package **without installing it** and does not change the installed game, even when the other app is absent.

1. Install a compatible **foreground** receiver as `sdmc:/switch/hacbrewpacklz.nro` before starting the shop. Both the detail and file-selection actions stay hidden until a shared background check succeeds. The result (including absence) is cached for this session; restart the shop after installing or replacing the receiver. The probe checks the NRO header, a 16 MiB size limit and two protocol markers, not authenticity. A background service alone is not a receiver.
2. Open the release's file selection view. Select exactly one NSP/NSZ update with the release's matching game ID and a nonzero numeric version. The action is intentionally unavailable for a base package, DLC, unlabelled versions, or a mixed selection.
3. Select **Stage for hacBrewPackLZ**. This saves the verified-length payload to the SD card and creates a pending handoff when complete. Bracket tags are eligibility hints, not proof of what the package contains.
4. In **Downloads**, select **Open hacBrewPackLZ** on the completed item. The shop rechecks the pending request and receiver off the UI thread, then checks the latest queue snapshot. Leaving the page cancels the open action, not the request. If the loader cannot switch apps or other work would be interrupted, open a compatible receiver manually. The final launch check runs after the UI exits and workers stop.
5. The receiver must independently verify the actual package, match the installed application and version, and ask before applying any change. A staged patch is not an indication the update was applied. If the receiver cannot accept it, the staged payload remains available.

Reopening the shop preserves the handoff mode. Completed downloads regain the Open action only for the matching inbox path and token. A transfer interrupted during copying is not automatically replayed: check for a pending request in the receiver before retrying. Existing ordinary download records are unchanged.

No code is shared with the receiver; the interface is a file format:

- Inbox: `sdmc:/switch/hbp-update-inbox/<token>/`, where `<token>` is 32 lowercase hexadecimal characters.
- The payload is named `update.nsp` or `update.nsz`. `request.txt` is the ready marker, published by renaming a temporary manifest after the payload has been closed and hashed.
- The manifest is exactly six ASCII LF-terminated lines: `HBP-UPDATE-1`, base application ID (16 lowercase hexadecimal characters), decimal update version, decimal byte size, payload basename, and SHA-256 of the payload (64 lowercase hexadecimal characters).
- Next-load receives `--hbp-update <token>` after the program argument; it never receives a caller-chosen executable or path.
- A SHA-256 check protects the transfer from corruption, not supplier authenticity. The receiver still has to reject packages that are not a compatible, newer patch for the intended title.

Host protocol test:

```sh
work=$(mktemp -d)
mkdir "$work/producer" "$work/present" "$work/absent"
clang++ -std=c++17 -Wall -Wextra -Werror pctest/test_hbp_update_handoff.cpp \
  source/utils/hash_utils.cpp -o "$work/producer-test"
"$work/producer-test" "$work/producer"
clang++ -std=c++17 -Wall -Wextra -Werror -pthread -D__SWITCH__ \
  -I_external/borealis/library/include pctest/test_hbp_receiver.cpp \
  source/download/hbp_receiver.cpp -o "$work/probe-test"
"$work/probe-test" "$work/present" present
"$work/probe-test" "$work/absent" absent
python3 -B pctest/check_i18n.py
python3 -B pctest/test_handoff_focus.py
bash pctest/check_handoff_layout.sh
```

Switch test (requires compatible builds of both apps): test one authorized installed title, confirm that staging does not affect launch, complete handoff, review before applying, then check version and launch. Also test cancellation, no receiver, a mismatched package, insufficient space, and the ordinary install route.
