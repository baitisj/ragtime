# Ragtime for Android: privacy

Effective 1 December 2026.

## The short version

- Ragtime's developers receive nothing from this app. It has no accounts, no analytics, no advertising and no crash reporting, and it talks to no server of ours.
- What you send with Ragtime goes on the air. Amateur radio is public: anyone in range can receive what you transmit, keep it and pass it on, and nobody, including us, can take it back.

## What the app sends, and to whom

Ragtime connects only to the Data2G modem you name in Settings, which is often an app on the same phone, or to a desktop Ragtime on your own network that you pair it with (below). While you are connected, the modem puts on the air:

- Your callsign, with everything you send. Identifying your station is a condition of an amateur licence. In many countries anyone can look a callsign up in a public register and find the licensee's name and postal address.
- Your locator, if you enter one. It is a Maidenhead grid square that you type yourself: four characters place you within about 100 by 200 km, six within about 5 by 10 km. Ragtime never reads this phone's location.
- The messages you type, the files you choose to send, and the voice clips you record and send.
- Small records that make the net work: check-ins, acknowledgements, whether you are in a ragchew or free, the checks and repair requests that go with files, and the name and version of this app.

All of it is sent in the clear. Amateur radio rules do not allow messages to be hidden by encryption, so Ragtime has none. A message addressed to one station is still heard by every station on the net, and a ragchew, though it is between two stations, can be received by anyone listening.

Other stations may store what they hear. Another operator's Ragtime keeps a log of the net just as yours does. We have no control over who receives your transmissions or what they do with them.

## Sitting at a desktop Ragtime

If you choose "A Ragtime on a computer" in Settings, the phone talks to that computer's Ragtime over your own network, and it is that station that transmits, with its callsign. The phone sends it what you type and do, and the files, pictures and voice clips you choose to send, which the computer keeps in its own folders; it sends the phone what its screen shows, and the pictures, clips and files you open. To find computers, the phone asks the network who runs Ragtime (mDNS); its name for itself (the phone's model) goes to the computer when you pair. Nothing between the phone and the computer is encrypted, so use it only on a network you trust. Pairing leaves a token for that computer in the app's private storage, never the code; Forget in Settings removes it.

## What stays on this phone

Your settings, your conversations, the stations you have heard and the files and voice clips you have sent and received are kept in the app's private storage. They are not part of Android's backups. Clearing the app's storage or uninstalling it removes them. A copy you make with Save a copy goes where you put it and is yours to look after.

## Permissions

- Network access, to reach the Data2G modem, or the desktop Ragtime you pair with and the network's mDNS to find it. Ragtime makes no other connection.
- Notifications and a foreground service, to keep the connection while you use other apps. An ongoing notification shows while it runs and can end it. While Ragtime is in the background, a notification also tells you when a station calls you, writes to you or offers you a file; it shows the station's callsign and what it sent, as your phone's notification settings allow.

- The microphone, for dictation and for voice clips, asked for the first time you press the microphone button beside a message or record a clip.
  - Dictation: what you say goes to your phone's speech recogniser, which turns it into text for the message line; nothing is sent until you press Send or say "send it". Where your phone can recognise speech on the phone itself (Android 12 and later, with its recogniser's language installed) Ragtime asks for that, and nothing you say leaves the phone. Otherwise your phone's recogniser may send the sound to its maker's service, under that service's own privacy terms. Ragtime keeps no sound from dictation.
  - Voice clips: the microphone is on only between Record and Stop. The clip is coded on the phone, and goes nowhere until you press Send; then it goes on the air like any file, and a copy stays with your sent files. Throw away discards it.

- The camera, for the + menu's Camera, asked for the first time you pick it. The camera is on only while its viewfinder is open, and takes one still when you press the shutter. The picture stays in the app's memory, and is not saved to your gallery: it goes nowhere until you press Send or Broadcast, then goes on the air like any picture, and a copy stays with your sent files. Cancel discards it.
- A second foreground service, while a Cool-chic picture is being fitted, which takes minutes. Its notification shows how far it has got and can stop it. The picture is fitted on the phone and goes nowhere until you send it.

Reading aloud uses your phone's own text-to-speech engine, and only voices installed on the phone, so the lines it reads do not leave the phone. Which station is read in which voice is kept in the app's private storage with the rest.

Ragtime asks for no location, contacts or storage permission.

## Demo mode

Demo mode's stations are simulated inside the app. Nothing leaves the phone.

## Children

Ragtime is not directed at children. Transmitting needs an amateur radio licence.

## Changes and questions

If this text changes, the date at the top changes with it. Ragtime for Android is open source; questions about it or about this text go to the project's issue tracker at https://github.com/baitisj/ragtime/issues.
