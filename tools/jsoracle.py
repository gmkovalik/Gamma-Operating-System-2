import os, subprocess, sys, tempfile, html, re

EDGE = r"C:\Program Files (x86)\Microsoft\Edge\Application\msedge.exe"
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def edge_output(script):
    page = "<meta charset=utf-8><pre id=o></pre><script>console.log=(...a)=>{o.textContent+=a.join(' ')+'\\n'}</script><script>%s</script>"
    with tempfile.TemporaryDirectory() as tmp:
        path = os.path.join(tmp, "t.html")
        with open(path, "w", encoding="utf-8") as f:
            f.write(page % script)
        dom = subprocess.run([EDGE, "--headless", "--disable-gpu", "--virtual-time-budget=5000", "--user-data-dir=" + os.path.join(tmp, "p"), "--dump-dom", path],
                             capture_output=True, timeout=60).stdout.decode("utf-8")
    return html.unescape(re.search(r"<pre id=\"o\">(.*?)</pre>", dom, re.S).group(1)).splitlines()


def main():
    bad = 0
    for path in sys.argv[1:]:
        want = edge_output(open(path, encoding="utf-8").read())
        got = subprocess.run([os.path.join(ROOT, "build", "jstest.exe"), path], capture_output=True, timeout=60).stdout.decode("utf-8").splitlines()
        for n in range(max(len(want), len(got))):
            w, g = want[n] if n < len(want) else "<none>", got[n] if n < len(got) else "<none>"
            if w != g:
                bad += 1
                at = next((i for i, (a, b) in enumerate(zip(w, g)) if a != b), min(len(w), len(g)))
                print("line %d\n  edge  ...%s\n  gamma ...%s" % (n + 1, w[max(0, at - 30):at + 60], g[max(0, at - 30):at + 60]))
        print("%s: %d lines compared" % (os.path.basename(path), len(want)))
    sys.exit(1 if bad else 0)


main()
