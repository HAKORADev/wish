for s in "A B" "C" "FILES & DISK"; do printf '[%s]\n' "$s"; done
for s in "A B" "C"; do case "$s" in "A B") echo AB;; *) echo other;; esac; done
case "FILES & DISK" in "FILES & DISK") echo HIT;; *) echo MISS;; esac
