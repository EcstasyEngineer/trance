# Controls

This is about the Blood version: `trance.exe`, which plays a show, and `tist.exe`, which steers it.

## At the player

| Key | What it does |
|---|---|
| **F2** | Opens and closes the menus. Over a full screen it also brings them back to the front. |
| **Escape** | Hides it, as Shift+F11 does. It does not quit: that is in the tray menu, or close the window. |
| **Space** | Paused, on or off. **P** does the same. |
| **M** | Muted, on or off. |
| **O** | The overlay. Once it is on, keys go to what is under it, so it ends in the menus or in the tray. |
| **N** | The next theme, as soon as it is loaded. |
| **Shift+F11** | Hidden, on or off, from any program. Hidden is unseen, silent and still. This, the tray icon or a remote brings it back. |

The letters, Space and F2 also work in the menus, except while you type; on a button or another control, Space works that one. There Escape leaves what is open, or closes the menus. An overlay lets clicks and keys through to
whatever is under it, so there only Shift+F11, the tray icon and a remote reach it.

### The tray icon

| Entry | |
|---|---|
| Hidden, Paused, Overlay | Ticked when it is so. The words stay the same. |
| Allow remote control | Ticked while other computers may steer. Ticking it opens the page with the pairing code. |
| Copy pairing code | Puts the code on the clipboard, for whoever sets up the other computer. Grey while remote control is not allowed. Windows is asked to keep it out of the clipboard history. |
| Menus | Opens them, in front of the show, also of an overlay. A double-click on the icon does the same. |
| Quit | Ends trance. |

How solid the overlay is has a slider on Now playing, while the overlay is on.

### The menus

Everything you change shows at once and is written nowhere. **Save show** at the top right writes it into the show's
`show.json`; **Undo changes** goes back to what the file says.

| Page | What is there |
|---|---|
| Now playing | Everything you change while it plays: paused, muted, overlay, hidden; how loud the drone is and how solid the overlay; full screen or window, and the headset's state; next theme; the inputs of the playing pattern; speed, zoom, spiral, colours; words to say now; the drone by name; one pattern or a few themes alone |
| Patterns | Which play and how often, and an editor that shows a mistake on its line, says what to type instead, and can play the text as you type. [The language](blood-pattern-language.md) |
| Themes | When they change: after some seconds, by chance, or only when you ask. Which play and how often, what each takes from the folder above it, single files in or out, each shown while the pointer rests on it |
| Sound | Mute, loudness, and the drone: one of eight by name, or your own, with up to 16 tones. With **Move together** the ear difference and the pulse of a tone follow its pitch, and the other way round |
| Show | Problems found, the folder |
| Remote control | Below. Only at the player. |

The drone is the only sound there is. Unless a show says otherwise it is the one called bimbo-drone, at -33 dB.

Tab goes from control to control, the arrows move a slider, Ctrl+1 to 6 open a page, Ctrl+S saves, Escape leaves what is
open.

## From another computer

Someone else can run the session, like a DJ: `tist.exe` shows the same menus, a small picture of the screen that is
renewed about once a second, and large controls first.

1. **At the player:** tick **Allow remote control** in the tray menu, or turn it on in the menus under Remote control. The
   page shows a pairing code such as `K7QD-M2XP-9RTW-4HJC` and this computer's address. **Copy pairing code** in the tray
   menu copies it. The first time, Windows asks
   whether trance may use the network: allow it for private networks.
2. **At the other computer:** start `tist.exe`. Players that allow it and are on the same network are listed. Otherwise
   type the computer's name or address. Enter the code. It is kept, so this happens once.

If the connection breaks, `tist` says so and tries again every few seconds. The show goes on meanwhile.

Where no trance runs on this computer, **Start trance** starts the one beside `tist.exe` with the show that played last.

### What a remote can do

It can see and change everything about the show that is playing: inputs, patterns, themes, words, colours, sound, screen,
paused, hidden. It can bring in the next theme, and play a pattern it sends as text.

It cannot open another folder, quit trance, name a file to read or write, list your files, learn where the show is on your
disk, or change whether remote control is allowed. Its requests are of a different, smaller kind that has no words for
these. It can save into the show's file only if you also turn on **Remotes may save**.

Whether remote control is allowed, and the code, belong to you on this computer. They are in
`%LOCALAPPDATA%\trance\remote.json`, never in a show, so opening somebody's show cannot turn it on. When it is off, trance
does not listen on the network at all. Turning it off, or pressing **New code**, ends every remote's connection at once.

### How safe it is

- The connection is encrypted, and nobody without the code can read it, change it or take part. It uses the Noise protocol
  framework's `NNpsk0` handshake with X25519, ChaCha20-Poly1305 and SHA-256.
- The code has 80 random bits. After five wrong codes from one computer, trance ignores that computer for a minute.
- **The cryptography comes from Blood's standard library, which nobody has audited.** Its results were compared with a
  second implementation, which finds mistakes but not every weakness. So use this on a home network you trust. Do not
  forward its port on your router. Across the internet use a VPN such as [Tailscale](https://tailscale.com/) or
  [WireGuard](https://www.wireguard.com/), and connect to the address it gives the other computer.
- Whoever has the code can show you anything the show's own pictures and any pattern can make, including fast flashing.
  Give it to people you trust with that. Shift+F11 hides everything, whatever a remote does.

It uses TCP port 8726, and UDP port 8726 to answer `tist` when it looks for players. trance never announces itself. Only
IPv4 is served.

## From a command line

`tist` with words after it does what they say, on this computer without any setting up:

```powershell
tist look                                  # what plays, and what can be steered
tist fps 90
tist inputs.depth 0.8 over 10s             # the pattern takes ten seconds; tist does not wait
tist next                                  # the next theme
tist next coast                            # this theme next, even if it is off
tist theme_change chance                   # or time, or off
tist theme_seconds 45
tist drone warm                            # drone alone lists them
tist sound.bed_db -30                      # how loud it is, from -60 to -6
tist themes.coast.on false
tist words.say let go / drift down
tist play drift                            # hold one pattern; play alone gives the choice back
tist save
```

| | |
|---|---|
| `tist help`, `tist help settings` | Every command; every setting with its range |
| `tist pair living-room K7QD-M2XP-9RTW-4HJC` | Gets to know another computer, once |
| `tist at living-room fps 90` | The same commands there |
| `tist prompt` | Asks line by line, with completion on Tab |
| `tist -` | Reads commands from standard input, for scripts |
| `tist check FOLDER` | What is wrong with a show, without playing it |
| `tist guide` | How to write a pattern |

A value out of range is refused, and the answer says what the range is.

`tist open FOLDER` starts trance if it is not running. It begins **hidden and silent**, because somebody may be using the
screen: `tist screen null` shows it the way the show says, and so does unticking Hidden in the tray.

The exit status is 0 when it worked, 1 when something was refused, 2 when no player runs. `--json` in front answers in
JSON.

Programs on the same computer talk to the player through a Windows named pipe that only the same user can open.
