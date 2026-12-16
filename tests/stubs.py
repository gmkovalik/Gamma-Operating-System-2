import re,subprocess,sys
# turn undefined names into stubs that stop the test when they are used
out=sys.stdin.read()
names=sorted(set(re.findall(r"undefined symbol: (\w+)",out)))
h=open("kernel/gamma.h",encoding="utf-8").read()
soft={"wm_invalidate","wm_toast","wm_invalidate_win"}
print('void panic(const char *);')
for n in names:
    if n.startswith(("ic_","font_","logo")) or n in("net","scr_w","scr_h","pci_count","pci_devs","caret_visible","storage_where","clip","C_"): print("char %s[4096];"%n)
    elif n in soft: print("void %s(void){}"%n)
    else: print('void %s(void){panic("%s is not here");}'%(n,n))
