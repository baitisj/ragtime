# Android: licences and notices

What is in the Android APK, what each licence asks for, and what Google
Play asks an app to show. It was made from the APK itself and from the
`releaseRuntimeClasspath` Gradle resolves. Redo it when a dependency, the
NDK or a native feature (pictures, voice, rig control) changes. This is
an engineering audit, not legal advice.

## What is in the APK

| Component | Where | Licence | What it asks of us |
| --- | --- | --- | --- |
| Ragtime: the C++ core, the Android adapter, demo mode's stations and the bench's fake host (`tests/FakeHost.*`), the Kotlin app | `libragtime_jni.so`, `classes.dex` | MIT, © 2026 Jeffrey Baitis | The copyright line and the MIT text in every copy: in About > Open source licences, read from the repository's `LICENSE` when the APK is built. |
| Files ported from Glissando (Data2GLink, SessionFiles, Sha256, HamText, Globe, Airtime's packing) | in the core | MIT here | Their headers say Jeff wrote them for Glissando and relicensed them. Nothing more than Ragtime's own notice. |
| AndroidX and Jetpack Compose, 74 modules (activity, compose ui/foundation/material3/material-icons-core, lifecycle, core, emoji2, profileinstaller and what they bring) | `classes.dex`, `libandroidx.graphics.path.so` | Apache-2.0 | A copy of the licence. None ships a NOTICE file (every jar and aar was scanned), so there is no NOTICE text to carry. |
| Kotlin standard library 2.0.0, kotlinx.coroutines 1.7.3, JetBrains annotations 23.0.0 | `classes.dex`, `kotlin/*.kotlin_builtins` | Apache-2.0 | The same. |
| Guava `listenablefuture` 1.0 (an empty placeholder AndroidX brings) | `classes.dex` | Apache-2.0 | The same. |
| LLVM libc++, libc++abi, libunwind and compiler-rt builtins, linked statically from NDK 28.2 | inside `libragtime_jni.so` | Apache-2.0 with LLVM exceptions | Nothing: the exception lifts the notice conditions for runtime code a compiler embeds. Listing it is a courtesy. |
| OpenJPEG 2.5.3, for JPEG 2000 pictures | inside `libragtime_jni.so` | BSD-2-Clause, © Université catholique de Louvain and others | Its copyright notices, conditions and disclaimer with the binary: in Open source licences, from `assets/licenses/openjpeg.txt`. |
| Ragtime's port of Cool-chic, for pictures a desktop sends that way (`image/src/coolchic/`) | inside `libragtime_jni.so` | BSD-3-Clause, © Orange; its fitting code follows SOAP, MIT, © Nikhil Vyas | Both notices with the binary: in Open source licences, read from `image/src/coolchic/` when the APK is built. |
| sotto, for voice messages (fetched at the commit `packaging/sotto.sh` pins) | `libsotto.so`, a library of its own | MIT, © 2026 baitisj and contributors | Its notice with the binary: in Open source licences, from `assets/licenses/sotto-mit.txt`. |
| Codec 2 (sotto's fork, `codec/codec2/` in sotto's repository), which sotto links | `libcodec2.so`, a library of its own | LGPL-2.1, © David Rowe and the Codec 2 contributors | See "Codec 2 and the LGPL" below. |
| Natural Earth coast, border, lake and admin-1 lines | tables in the core (`core/src/globus/`) | Public domain | Nothing. A credit is welcome. |
| HamText table 0 | a table in the core | Ragtime's own | Built from Ragtime's and Glissando's own chat lines and docs (`tools/ham_table/`). |

83 Java and Kotlin modules resolve, every one Apache-2.0. The native
libraries need only `libm`, `libdl` and `libc` from the system, and
`libsotto.so` needs `libcodec2.so` beside it.

## What is not in it

Checked by the libraries' strings and the build flags
(`android/app/src/main/cpp/CMakeLists.txt` turns each off): Hamlib
(LGPL), libheif and libde265 (LGPL-3), RNNoise and libwebp (BSD),
wxWidgets, and anything of Data2G's (Artistic-2.0 with its interface
exception). Pictures bring no copyleft code: the phone reads WebP and
HEIF with Android's own decoders, so neither libwebp nor the LGPL libheif
comes with them.

## Codec 2 and the LGPL

Codec 2, through sotto, is the APK's only copyleft code. LGPL-2.1 lets a
program use a library under it, on terms, without the program coming
under it; Raggety meets them this way:

- **A library of its own, never linked.** `libcodec2.so` sits beside
  `libsotto.so` in the APK. `libragtime_jni.so` links neither: core's
  `voice::Sotto` opens `libsotto.so` with `dlopen`, as the desktop does
  (section 6(b), "a suitable shared library mechanism"). Raggety works
  without them, saying voice is missing.
- **Replaceable.** Raggety's whole source is public and MIT, and builds
  both libraries from source (`cmake/FetchSotto.cmake`), so anyone can
  build the APK with a Codec 2 of their own. A signed APK can't have
  one file swapped inside it, but a rebuilt one, signed by its builder,
  installs the same way; that is the usual reading for an app store.
- **Its source.** The exact source is sotto's repository at the pinned
  commit, folder `codec/codec2/`. Open source licences names it beside
  the LGPL's full text (`assets/licenses/codec2-lgpl-2.1.txt`), as
  section 6 asks. If the APK is ever handed out where that repository
  might not be reachable, carry the source with it, or a written offer.
- **Its notices.** The LGPL's text and Codec 2's copyright, in the app.

The two licence files in `android/app/src/main/assets/licenses/` are
copies of the fetched ones; the native build fails if they differ, so
the app's notices follow the pin.

## What appears in the app

All three are in the app (`Notices.kt`, checked by `AboutTest`).

1. **An "Open source licences" page**, reached from About Ragtime, with:
   - Ragtime, `Copyright (c) 2026 Jeffrey Baitis`, and the MIT licence in
     full.
   - The Apache License 2.0 in full, once, and under it the names it
     covers: AndroidX and Jetpack Compose (The Android Open Source
     Project), Kotlin and kotlinx.coroutines (JetBrains), Guava (Google).
   - OpenJPEG's notice and the Cool-chic port's (with SOAP's), each in
     full: BSD and MIT ask for them with every binary.
   - sotto's MIT notice, and Codec 2's: the LGPL-2.1 in full, its
     copyright, that it is a library the operator may replace, and where
     its source is.
   - As courtesies: the LLVM runtime libraries (Apache-2.0 with LLVM
     exceptions) and Natural Earth (public domain).

   The page is checked-in text, checked against
   `./gradlew :app:dependencies` when dependencies change. Google's
   `oss-licenses-plugin` would generate it but pulls in Google Play
   services, which a ham radio app that may also go to F-Droid does not
   want.

2. **A privacy policy**, as a link or as text inside the app, and its
   URL in Play Console. The text is [ANDROID_PRIVACY.md](ANDROID_PRIVACY.md),
   shown in About and from Settings, beside a line under the callsign
   that says it goes out with everything sent; its page on the public
   repository can be the URL Play asks for. Google asks this of
   every app, including ones that collect nothing. Ragtime's is short and
   says what is true: the developer receives nothing; the callsign,
   locator, messages and files go only to the Data2G host the operator
   names and from there on the air, in the clear, to anyone listening
   (amateur radio is never encrypted); history and received files stay in
   the app's private storage; there are no accounts, ads or analytics.

3. **The ongoing notification** while connected, with its way to stop.
   Play Console wants the foreground service
   declared (type `specialUse`, with the manifest's subtype text) and a
   short video of the operator pressing Connect and the notification
   appearing.

Nothing else is required on screen by the licences or by Play. Demo
mode's bar already says the stations are simulated.

## Publishing on Google Play

The app has not been submitted. Not licence matters, but they stop a
submission or should be settled first:

- **Target API.** Play takes new apps and updates only if they target a
  recent Android: API 36 (Android 16), which the app targets.
- **Signing.** A release build signed with an upload key, as an Android
  App Bundle; the debug build is signed with a development key. 64-bit
  and 16 KB page support are in place.
- **The demo's callsigns** are invented: real prefixes with Q-signal
  suffixes (W1QSO, K7QTH, DL3QRM, F5QRN) and made-up names. The FCC
  assigns no suffix from QRA to QUZ, so the American two cannot be
  anyone's. For the German and the French one no such rule was found:
  look them up in those countries' registers before publishing.
- **The package name**, `org.ragtime.radio`, can never be changed once
  it is on Play: settle it, and who publishes, before the first upload.
- **The Data safety form** is a judgement, and worth settling before the
  listing is written. Nothing reaches the developer, which argues for
  "no data collected". But Google's form defines collecting as sending
  data off the device, whoever receives it, and Ragtime exists to send
  the operator's callsign, locator, messages and files off the device.
  The careful answer declares those (a user ID, approximate location,
  messages, files) as collected for app functionality, says truthfully
  that they are **not** encrypted in transit, and treats the sharing as
  the operator's own act, which the form exempts. The privacy text
  already says the same in plain words.

## Sources

- [Target API level requirements for Google Play apps](https://developer.android.com/google/play/requirements/target-sdk)
- [Google Play User Data policy](https://support.google.com/googleplay/android-developer/answer/10144311)
- [Understanding foreground service requirements](https://support.google.com/googleplay/android-developer/answer/13392821)
- [Foreground service types](https://developer.android.com/develop/background-work/services/fgs/service-types)
