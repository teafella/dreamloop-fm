# FM-1 sync

The saved data to and from a computer over USB-MIDI, as SysEx. Code: `app/pl_sync.c`.

The saved data is 24 blocks of 4 KB (the app's flash sectors 0..23): the song in work, the library and the user
sounds, as they lie. A block that was never written reads as all 0xFF.

Every message is `F0 7D 'F' 'Y' cmd … F7`. Bytes over 7 bits are packed as in the screen mirror: before each 7 bytes,
one byte of their top bits (bit i: byte i).

| To the FM-1 | From the FM-1 |
|---|---|
| `01` who are you | `02 protocol format blocks features ready "dreamloop" 0 version 0` |
| `03 block chunk` read 256 bytes (chunk 0..15) | `04 block chunk status [data sum0 sum1]` status 0 ok, 1 busy, 2 no such chunk |
| `05 format` may I replace your saved data | `06 answer` 0 no, 1 yes, 2 asking on the screen: ask again |
| `07 block chunk data sum0 sum1` | `08 block chunk ok` |
| `09` that was all | `0A was_writing`; the FM-1 restarts if anything was written |
| `0B` never mind | `0C was_writing` |
| `20` play once, for a recording | none; the PLAY lamp stays lit while it plays |

- `sum` is the sum of the chunk's 256 bytes, 14 bits, low 7 first.
- `ready` is 0 while it plays or a save is waiting; reads answer status 1 then. Stop it and wait a few seconds.
- A block is written when its 16th chunk arrives, so send each block's chunks together and wait for each answer.
- `format` is 1. A write with another number is refused.
- On the screen, ENV says yes and any other key says no. While it is being written the panel does nothing. A writer
  that goes quiet for 15 s is treated as gone.
