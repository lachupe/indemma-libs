# Marked character reads

A frontend that sees `quiet >= 2` in `MMapper.Session.State` may send
`MMapper.Input.Quiet {"id":"sheet-42","text":"info","sheet":true}`.
Use a fresh ID for each request. Earlier cores can read the usual plain
`info` but do not understand this option. Plain reads, MMXP and MMAB
continue to use their existing paths.

This request always uses the automatic command gate. The core formats the
command and matches its opening and closing token at line boundaries.
It collects at most 32 lines and 1024 characters of candidate data.
It releases interrupted, unrelated and unrecognizable output to the
terminal. Only a recognized reply is hidden. Command history and
`MMapper.Input.Reply.text` use the logical command `info`.

Use `MMapper.Input.Reply.sheet` only for the current character's matching
ID when `status` is `done` and `complete` is true. Its `lines` are empty.
Fields MUME withheld are absent. A zero is a value.

| Fields | Type and meaning |
| --- | --- |
| `citizen`, `warFame` | Strings from %c and %K. Keep the citizenship identifier separate from the list of welcoming places. |
| `playedHours` | Integer hours from %P. |
| `ob`, `db`, `pb`, `armour`, `wimpy` | Integer combat bonuses, armour absorption and flight threshold. |
| `hp`, `maxhp`, `mana`, `maxmana`, `mp`, `maxmp` | Integer current and maximum pools. |

The frontend should record the revision of each pool when requesting
the read, ignore incomplete pairs and keep any newer GMCP observation.
A returned token identifies this reply only. It cannot certify the effect
of another game command.
