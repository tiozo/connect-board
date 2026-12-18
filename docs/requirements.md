# Connect Board: basic requirements and status

Status date: 2026-12-18, on Docker Desktop for Windows. "Verified by" names the automated test
that exercises it: **UI** (real screens, fake server), **client** (app logic, fake server),
**end-to-end** (two app clients, real server and database) or **server** (API tests).

| ID | Requirement | Status | Verified by |
|---|---|---|---|
| F1 | Join with an invite code and a nickname; the device key is the login, with no email or password | Done; the key file on desktop is not encrypted | UI, client, end-to-end, server |
| F1 | One invite link or QR code fills in the server and code, so a friend only types a nickname | Done on desktop; opening the app from the link needs the Android build | UI, client, end-to-end, server; QR and page checked by hand |
| F1 | Sign in on launch, and renew an expired session unnoticed | Done | client, end-to-end |
| F1 | Sign-out, or losing the account, clears private data and drafts | Done | UI, client |
| F2 | Create, copy and cancel single-use 24-hour invites | Done | UI, end-to-end, server |
| F2 | See who sent a code before accepting it | Done | UI, end-to-end |
| F3 | Send a note, JPEG, PNG or animated GIF to one friend | Done | UI, end-to-end |
| F3 | Reject blank, too long, empty, unsupported or oversized content before sending | Done | UI, client |
| F3 | Pending, delivered and failed states; a retry never sends twice | Done | UI, client, server |
| F4 | Newest-first board with paging and refresh | Done | client, server |
| F4 | Refresh when the app resumes, and pull to refresh | Done, not tested | none |
| F4 | Viewer with swipe, zoom and GIF pause; returns to the same scroll position | Done with a mouse; pinch not tested | UI |
| F5 | Hide a received post | Done | client, end-to-end |
| F5 | Retract a sent post for both people | Done | UI, end-to-end |
| F5 | Remove a friend; block and unblock | Done | client, end-to-end |
| F6 | Delete the account, its posts, nickname and login key | Done | client, end-to-end, server |
| F6 | Delete accounts nobody has signed in to for 90 days | Done | server |
| F7 | A post exists for 24 hours, then is unreachable for both people and permanently deleted, pictures included. Backups never contain posts | Done | UI, client, server; backup checked by hand |
| F8 | Photos are stored and sent at no more than 2048 px, with a 480 px preview | Done | client, end-to-end, server |
| F9 | Each account can send up to 100 posts and 200 MiB of pictures in 24 hours | Done | server |
| F9 | Joining, signing in, invite codes and general requests are limited per address or account | Done; addresses behind the home tunnel not checked yet | server |

The server stops showing a post at exactly 24 hours. The cleanup job deletes it within the next
15 minutes. GIFs keep their original size, so the sending limit is what contains them.

The app opens in a window through `dev/run.sh`. Nobody has clicked through it by hand yet.

## Still open before a pilot

- Android build, with the device key in the Android Keystore, plus touch and screen-reader checks on a phone
- Backups: remove old backups, fix the restore checksum path, and match the PostgreSQL client to the
  server. Version 17 tools restore the data into the version 16 server but report an error
- Staging deployment, load test and recovery rehearsal

## Outside the product scope

Public profiles, groups, forwarding, comments, reactions, push notifications, offline sending
and end-to-end encryption.
