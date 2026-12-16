#!/system/gsh
# Attacks Gamma in every way security.app knows. Save your work first.
# Put security.app and this file in Documents, then type:  sh security.sh
echo "== 1. Questions to the kernel"
./security.app
./security.app >/dev/null
./security.app | tail -3
./security.app fuzz
echo "== 2. Programs that break the rules (each must be stopped)"
for t in null kernel peek top fixed code data flags trap1 trap2 trap3 trap4 trap5 trap6 trap7 trap8 trap9; do
    ./security.app c $t > attack.tmp 2>&1
    if grep -q "was stopped" attack.tmp; then echo "  ok    $t was stopped"; else cat attack.tmp; fi
done
echo "== 3. Damaged program files (each must be refused)"
for t in a b c d e f g h i j k w; do
    ./security.app d $t
    rm -f broken.app; cp security-broken.dat broken.app
    if [ ! -f broken.app ]; then echo "  WEAK  damaged file $t was never made"; fi
    ./broken.app c code > attack.tmp 2>&1
    if grep -q "WEAK" attack.tmp; then echo "  WEAK  damaged file $t could run"; else echo "  ok    $t: $(tail -1 attack.tmp)"; fi
done
echo "== 4. Secrets of other programs"
./security.app secret
./security.app look
echo "== 5. Greedy programs (Gamma must go on working)"
./security.app hog
./security.app flood | tail -1
./security.app fill
echo "== 6. Attacks from G+ programs"
g+ 'say load("wifi-networks.txt")' > attack.tmp 2>&1
if grep -q "Cafe" attack.tmp; then echo "  WEAK  G+ reads Wi-Fi keys"; else echo "  ok    G+ cannot read Wi-Fi keys"; fi
g+ 'save("settings.txt", "apps http://bad.example/")' > attack.tmp 2>&1
if grep -q "bad.example" settings.txt 2>/dev/null; then echo "  WEAK  G+ changes the settings"; else echo "  ok    G+ cannot change the settings"; fi
g+ 'save("made.app", "x")' > attack.tmp 2>&1
if [ -f made.app ]; then echo "  WEAK  G+ adds programs"; else echo "  ok    G+ cannot add programs"; fi
echo 't = "x"' > bomb.gp; echo 'repeat 60 times' >> bomb.gp; echo '  t = t + t' >> bomb.gp; echo 'end' >> bomb.gp
g+ -f bomb.gp; echo "  ok    Gamma survived a G+ text that doubles 60 times"
echo 'l = [1]' > bomb.gp; echo 'repeat 60 times' >> bomb.gp; echo '  l = l + l' >> bomb.gp; echo 'end' >> bomb.gp
g+ -f bomb.gp; echo "  ok    Gamma survived a G+ list that doubles 60 times"
rm -f bomb.gp security-broken.dat attack.tmp broken.app security.tmp security-fill-*.tmp
echo "== finished"
