# Decision log

## Phase 0, 4 December 2026

- **Reuse the R5 SDK sample build as the executable template.** MCP reported GCC `3.0-psion-98r2` and built bundled E32 Hello successfully. Its custom source endpoint ran with flags limited to `-march=armv4t -c`, then failed to find the R5 headers. With approval, the benchmark used the dedicated Synology SDK SSH account for compile, link and conversion. The adjacent local PatiSonic folder contained no recipe, so the verified Hello MARM executable recipe provided the startup and UID conventions.
- **Probe the stock Window Server path.** The R5 SDK has backed-up windows and bitmap blits. The benchmark includes scanline upload, colour conversion as needed, and a per-frame server round trip. It avoids direct framebuffer access, ROM modifications and custom drivers.
- **Probe A-law output from the SDK sound channel.** `RDevSound::PlayAlawData` is declared in R5 and the ER5 branch of the archived Frozen Bubble port uses it. Its other mixer variant references `CMdaAudioOutputStream`, whose header was absent at the expected R5 SDK archive include path. Treat that API as unverified for this target. If device tests support A-law and a native PCM route remains unavailable, evaluate conversion from AVI PCM at the platform audio boundary against CPU budget and sound quality.
- **Use existing examples as API evidence.** The Frozen Bubble archive includes GPL-2.0-or-later notices. The benchmark uses original code and SDK declarations. No third-party implementation or decoder source was incorporated.
- **Keep Phase 0 isolated.** The workspace arrived without usable Git metadata, history or a remote. The Phase 0 files are committed to a standalone `phase-0` branch, with a portable Git bundle. No main branch or remote change was made.
