"""Makes kernel/certs.c: the root certificate authorities Gamma 2 trusts for HTTPS.
The list is Mozilla's (the same one Firefox and Python's certifi use). Only each root's
name and public key are kept."""
import base64, os, re, sys
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

def tlv(b, i):
    tag = b[i]; l = b[i + 1]; j = i + 2
    if l & 0x80:
        k = l & 0x7F; l = int.from_bytes(b[j:j + k], "big"); j += k
    return tag, j, j + l          # tag, value start, end

def parts(der):
    _, s, e = tlv(der, 0)          # Certificate
    _, ts, te = tlv(der, s)        # tbsCertificate
    i = ts
    items = []
    while i < te:
        tag, vs, ve = tlv(der, i)
        items.append((tag, i, ve))
        i = ve
    if items[0][0] == 0xA0: items = items[1:]
    # serial, sigalg, issuer, validity, subject, spki
    subj = der[items[4][1]:items[4][2]]
    spki = der[items[5][1]:items[5][2]]
    return subj, spki

def main():
    import certifi
    pem = open(certifi.where(), encoding="ascii", errors="ignore").read()
    blocks = re.findall(r"# Label: \"([^\"]*)\".*?-----BEGIN CERTIFICATE-----(.*?)-----END CERTIFICATE-----", pem, re.S)
    data = bytearray(); table = []
    for label, b64 in blocks:
        der = base64.b64decode("".join(b64.split()))
        subj, spki = parts(der)
        table.append((label, len(data), len(subj), len(data) + len(subj), len(spki)))
        data += subj + spki
    out = ["/* made by tools/mkcerts.py from Mozilla's list of trusted root authorities. Do not edit. */",
           '#include "crypto.h"', '#include "x509.h"', "", "static const u8 root_data[] = {"]
    for i in range(0, len(data), 24):
        out.append("    " + ",".join("0x%02x" % x for x in data[i:i + 24]) + ",")
    out.append("};")
    out.append("static const u32 root_tab[][4] = {")
    for label, so, sl, ko, kl in table:
        out.append("    {%d, %d, %d, %d},   /* %s */" % (so, sl, ko, kl, label.replace("*/", "")))
    out.append("};")
    out.append("const int x509_nroots = %d;" % len(table))
    out.append("void x509_root(int i, const u8 **s, usize *sl, const u8 **k, usize *kl) {")
    out.append("    *s = root_data + root_tab[i][0]; *sl = root_tab[i][1]; *k = root_data + root_tab[i][2]; *kl = root_tab[i][3];")
    out.append("}")
    open(os.path.join(ROOT, "kernel", "certs.c"), "w", encoding="ascii").write("\n".join(out) + "\n")
    print("roots:", len(table), "bytes:", len(data))

main()
