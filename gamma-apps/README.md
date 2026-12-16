# Gamma apps

Apps for [Gamma 2](../README.md). They are written in G+, the language that comes with it.

To get them, open **Apps** on the Gamma desktop and press **Get more**. Nothing here needs to be downloaded by hand.

## What is here

| App | Group | Version | What it does |
| --- | --- | --- | --- |
| Blocks | Games | 1.0 | Fill whole rows with the falling pieces to make the rows go away. |
| Chess | Games | 1.0 | Play against the computer, or with a friend at the same screen. |
| FreeCell | Games | 1.0 | All cards are open, and nearly every game can be won. Use the four free cells well. |
| Life | Games | 1.0 | Cells that live and die by simple rules. Draw some, press Go, and watch what they do. |
| Merge | Games | 1.0 | Slide the numbers with the arrow keys. Two equal ones melt into one. Can you reach 2048? |
| Mines | Games | 1.0 | Open every square that has no mine. A number tells how many mines touch that square. |
| Noughts and Crosses | Games | 1.0 | A G+ app for two players. X goes first. |
| Snake | Games | 1.0 | A G+ game. Steer with the arrow keys, eat the red apples, don't bite yourself. |
| Solitaire | Games | 1.0 | Build all four suits from the ace to the king. |
| Calendar | Office | 1.0 | Click a day, type a note for it and press Enter. Notes are kept in calendar.txt. |
| Contacts | Office | 1.0 | An address book with a search. Click a field, type, and it is saved when you press Enter. |
| Sheets | Office | 1.0 | A small spreadsheet. Click a cell, type a number, a word or a formula, press Enter. |
| Slides | Office | 1.0 | Make a talk: a title and a few points on every slide, then press Show. |
| Tasks | Office | 1.0 | A list of things to do. Type a task and press Enter. Click it when it is done. |
| Writer | Office | 1.1 | Write letters and reports with titles, headings and lists. |
| Budget | Tools | 1.0 | Write down what comes in and what goes out, and see where the money went. |
| Clock | Tools | 1.0 | A G+ app with hands that move. Uses sin() and cos() for the circle. |
| Convert | Tools | 1.0 | Changes one unit into others: lengths, weights, temperatures and more. |
| Flash Cards | Tools | 1.0 | Learn words, dates or anything else. Cards you know come back less often. |
| Graphs | Tools | 1.0 | Draws formulas with x in them, like x^2 - 3 or 2 * sin(x). |
| Habits | Tools | 1.0 | Tick off the things you want to do every day, and see how long you keep it up. |
| Sketch Pad | Tools | 1.0 | A G+ app. Pick a color, then drag on the paper to draw. |
| Tally Counter | Tools | 1.0 | A G+ app. Click + to count, - to go back, Reset to start again. |
| Timer | Tools | 1.0 | A stopwatch with laps, and a countdown that tells you when the time is over. |
| Typing | Tools | 1.0 | Practise fast typing. It counts your speed and your mistakes. |

## Separate programs

The folder `programs` has two ready programs that run outside the kernel: `security` attacks Gamma to check its protection, and `post` sends messages between programs. They are not in the Apps window. In the Terminal, for the 64-bit edition (use `security32.app` or `securityarm.app` for the others):

```
wget https://raw.githubusercontent.com/gmkovalik/Gamma-Operating-System-2/main/gamma-apps/programs/security64.app -O security.app
wget https://raw.githubusercontent.com/gmkovalik/Gamma-Operating-System-2/main/gamma-apps/programs/security.sh -O security.sh
sh security.sh
```

## Changing an app

1. Edit its file in `gplus` (or `gplus/extra`) of this repository.
2. Raise the version on its `# App:` line, for example from 1.0 to 1.1. Gamma offers an update only when the number is higher.
3. Run `python tools/mkrepo.py` and push the folder `gamma-apps`.

`index.txt` has one line for every app: file, version, group, title, size, SHA-256, the parts it needs, and what it does. Gamma refuses a download that does not match its size and SHA-256. `index.sig` is the signature of that list; Gamma refuses a list that was not signed with the maker's key.

## Drivers

`drivers.txt` is written by hand. Gamma's Network and Devices windows look in it for files that a device needs. Each line has: the device numbers, title, file name in Documents, where to download it, size, SHA-512, the file inside the package, and a sentence about its licence. The files themselves stay with their makers; none are stored here. `drivers.sig` is the signature, made by `tools/mkrepo.py`.
