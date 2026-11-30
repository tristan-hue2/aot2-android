import os, struct, hashlib

# --- UPDATE THESE TWO PATHS IF NEEDED ---
romfs_dir = "/sdcard/aot2_romfs"
main_path = "/sdcard/aot2_nsp/exefs/main"

print("=== 1. ROMFS FILES ===")
if os.path.exists(romfs_dir):
    files = []
    for root, _, filenames in os.walk(romfs_dir):
        for f in filenames:
            full = os.path.join(root, f)
            rel = os.path.relpath(full, romfs_dir)
            size = os.path.getsize(full)
            with open(full, "rb") as fp:
                magic = fp.read(16)
            files.append((size, rel, magic[:8].hex(), magic[:4]))
    files.sort(reverse=True)
    for size, rel, h, a in files:
        asc = "".join(chr(b) if 32 <= b < 127 else "." for b in a)
        print(f"{size/1024/1024:8.2f} MB | {h} ({asc}) | {rel}")
else:
    print("RomFS dir not found - run hactool first!")

print("\n=== 2. EMBEDDED GLSL SHADERS IN MAIN ===")
if os.path.exists(main_path):
    data = open(main_path, "rb").read()
    idx = 0
    count = 0
    with open("embedded_glsl.txt", "w") as out:
        while True:
            idx = data.find(b"#version ", idx)
            if idx == -1:
                break
            end = data.find(b"\x00", idx)
            src = data[idx:end].decode("utf-8", errors="ignore")
            h = hashlib.sha256(src.encode()).hexdigest()[:16]
            print(f"Shader #{count} | offset=0x{idx:x} | len={len(src)} | sha256={h}")
            out.write(f"=== SHADER {count} (0x{idx:x}, {h}) ===\n{src}\n\n")
            count += 1
            idx = end
    print(f"Saved {count} shaders to embedded_glsl.txt")
else:
    print("main binary not found!")
