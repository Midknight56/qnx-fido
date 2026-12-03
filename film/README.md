# Keygate film

From this worktree, run these commands in PowerShell.

~~~powershell
wsl.exe -d Ubuntu-24.04 -- bash -lc 'bash film/make.sh capture qnx-fido-g1-1'
wsl.exe -d Ubuntu-24.04 -- bash -lc 'bash film/make.sh check'
~~~

The first command builds in a temporary Linux folder and starts a fresh QNX
guest with the project machine runner. It needs the QNX 8.0 kit, Asciinema
2.4.0, Python with Pillow and pyte, FFmpeg, FFprobe and Tesseract. The browser
runs without a window. Set KEYGATE_BROWSER to the path to a different
compatible Chromium binary if the browser in the runner cache is absent.

Clips 1 to 4 show one live shell on QNX. Asciinema saves its terminal output
and the time of each event. The film plays back that file at its original
speed. The service opens for 20 seconds, as passed to the real launcher.
The same clock write runs while locked, while open and after expiry.

The bridge and driver start before recording. The key is the repository's
software key. The host presses and holds its touch input for the direct
verification and the launcher's separate verification. The wrong key and
replayed answer use the repository's existing refusal inputs. This run uses
a QNX guest and a software key. It supplies no physical key or board footage.

In clip 04 the different key is refused at 1.2 seconds. The replayed answer
is refused at 6.3 seconds. Its counter is higher than the last accepted
counter, but its signature is for an earlier request. The matching audit
rows come into view at 2.0 and 7.0 seconds. Both refusal lines stay visible
through the end of the clip.

While the guest session runs, the host reads its audit file through a second
connection. The product renderer turns that copy into the audit page. A
hidden browser reloads the real page after each action. The right panel uses
those screenshots on the same clock as the terminal. Clip 5 shows the full
page captured during that same recording. It contains all eight audit rows.
Clip 6 is the only drawn card. Its ten rows and three runs come from the
[saved gate table](../evidence/gate/gate-3-runs-2026-12-03.md).

Join the six silent clips in number order. The first five captions are in
the picture. The exact six planned captions are in
[captions.srt](../evidence/film/captions.srt). The sixth line uses a word the
brief bars from the picture. Leave that line in the separate file.

The live clips each point to their raw cast and frame folder. The frame lists
record capture times and reuse a screenshot when its pixels match. The three
stills come from the unlock, refusal and gate clips. The check reads back all
videos and stills, checks the caption words and times, scans the cast and uses
Tesseract to read every raw screenshot and every two seconds of video.
