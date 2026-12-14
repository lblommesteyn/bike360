# QNX Global Hackathon submission checklist

**Deadline: Tuesday Dec 15, 2026, 2:00 pm Eastern.** Drafts can be saved on Devpost before then; nothing can change after.

## Required by the rules

| Item | Status |
|---|---|
| Public repo on GitHub, GitLab or Bitbucket | pending (main session is setting up `bike360` on GitHub) |
| Open-source LICENSE file, detected and shown in the repo's About section | pending (MIT planned) |
| Repo shows it really builds for and runs on QNX 8.0: qcc Makefile target, QNX-specific source, the `mkqnximage` snippets in `qnx/qnx-image/` | code done; snippets being moved into the repo |
| Build and run instructions naming the QNX version (SDP 8.0), the target (QEMU x86_64 via `mkqnximage --type=qemu`) and the toolchain (`qcc -Vgcc_ntox86_64`, GCC 12.2) | pending README update |
| Category selected: **Automotive & Mobility** | do on the form |
| Text description of features and functionality | drafted: `docs/submission/devpost.md` |
| Evidence of QNX use, with files and functions identified for reviewers | drafted in the devpost.md "QNX-specific technology" table |
| Demo video: under 3 minutes, public on YouTube, shows the project running on QNX, no copyrighted music, no third-party trademarks | script drafted: `docs/submission/video-script.md`; recording pending |
| Project is new during the submission period (Nov 2 to Dec 15, 2026), or the update is explained | the QNX system was built during the period; mention that the earlier Python lidar prototype predates it, if it does |
| English materials | yes |

## Bonus prizes (a project can win one bonus)

| Item | Status |
|---|---|
| Best Use of QNX-specific Technologies: no separate field; judged from the submission. Make sure the description names runmask isolation, SCHED_SPORADIC, boot-image start, resource manager and message passing, and tracelogger | covered in devpost.md |
| Best Codelab/Tutorial: tutorial URL in the designated form field. Must be authored during the submission period and teach a task on QNX 8.0 | drafted: `docs/submission/tutorial.md`. Publish it (repo docs page or lukeblom.fyi) and paste the URL |

## Before you press submit

- [ ] Replace every `https://github.com/lblommesteyn/bike360` in devpost.md, tutorial.md and the video end card.
- [ ] Confirm `qnx/resmgr.c` exists and the devpost.md row about it matches what shipped. Remove the row if it didn't ship.
- [ ] Repo README build steps tested once from a clean clone.
- [ ] Video under 3:00, public, link pasted.
- [ ] Pass counter reset before recording; no personal info visible on screen.
- [ ] Screenshots for the Devpost gallery: Radar view, close-pass red state, System tab with the kernel trace card.
- [ ] Community Choice voting runs Jan 15 to 29, 2027: share the project link then.
