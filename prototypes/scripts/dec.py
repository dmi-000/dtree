import sys
for line in sys.stdin:
    w = line.split()
    out = [w[0]] + [("" if h == "." else bytes.fromhex(h).decode("latin1")) for h in w[1:]]
    print(out[0], out[1:] if w[0] == "pack" else out[1:])
