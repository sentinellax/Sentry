#!/usr/bin/env python3
"""
convert_to_sent.py - Conversor PC -> SENTRYps3 (.sent / .sentr)
Gera pacotes nativos para PS3 (RSX) com:
  - Header binario 64 bytes (Little-Endian)
  - TOC binaria O(1) (32 bytes por fatia fisica, separando logical_page de slice)
  - Payloads DXT1/BC1 (blocos 4x4, 8 bytes/bloco) alinhados a 128 bytes
  - Pre-fatiamento automatico multiplo de 4 px para Webtoon sem costura

Uso:
  python convert_to_sent.py entrada.cbz saida.sent [--webtoon] [--rtl] [--max-w 1280] [--slice-h 1024]
  python convert_to_sent.py pasta_imagens/ saida.sentr --webtoon
"""

import argparse
import os
import re
import struct
import sys
import threading
import zipfile
from io import BytesIO

try:
    from PIL import Image
except ImportError:
    raise SystemExit("Erro: instale Pillow primeiro -> pip install pillow")

SENT_MAGIC = b"SENT"
SENT_VERSION = 1
SENT_ALIGN = 128

PIX_DXT1 = 1
PIX_R5G6B5 = 2
PIX_ARGB8888 = 3

IMG_EXTS = (".jpg", ".jpeg", ".png", ".webp", ".bmp", ".gif")


def natural_key(s: str):
    return [int(t) if t.isdigit() else t.lower() for t in re.split(r"(\d+)", s)]


def align_up(v: int, a: int = SENT_ALIGN) -> int:
    return (v + a - 1) & ~(a - 1)


def rgb888_to_rgb565(r: int, g: int, b: int) -> int:
    return ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3)


def encode_dxt1_rgba(img: Image.Image) -> tuple[bytes, int, int, int]:
    """Codifica uma imagem Pillow RGB/RGBA para DXT1/BC1 linear (blocos 4x4, Little-Endian)."""
    # Garante multiplo de 4 px
    w, h = img.size
    nw = max(4, (w + 3) & ~3)
    nh = max(4, (h + 3) & ~3)
    if (nw, nh) != (w, h):
        canvas = Image.new("RGB", (nw, nh), (0, 0, 0))
        canvas.paste(img.convert("RGB"), (0, 0))
        img = canvas
    else:
        img = img.convert("RGB")

    px = img.tobytes()
    out = bytearray()
    row_bytes = nw * 3

    for by in range(0, nh, 4):
        for bx in range(0, nw, 4):
            block = []
            min_r, min_g, min_b = 255, 255, 255
            max_r, max_g, max_b = 0, 0, 0
            for dy in range(4):
                off = (by + dy) * row_bytes + bx * 3
                for dx in range(4):
                    p = off + dx * 3
                    r, g, b = px[p], px[p + 1], px[p + 2]
                    block.append((r, g, b))
                    if r < min_r: min_r = r
                    if g < min_g: min_g = g
                    if b < min_b: min_b = b
                    if r > max_r: max_r = r
                    if g > max_g: max_g = g
                    if b > max_b: max_b = b

            c0 = rgb888_to_rgb565(max_r, max_g, max_b)
            c1 = rgb888_to_rgb565(min_r, min_g, min_b)
            if c0 < c1:
                c0, c1 = c1, c0
                max_r, max_g, max_b, min_r, min_g, min_b = min_r, min_g, min_b, max_r, max_g, max_b

            if c0 == c1:
                bits = 0
            else:
                pal = (
                    (max_r, max_g, max_b),
                    (min_r, min_g, min_b),
                    ((2 * max_r + min_r) // 3, (2 * max_g + min_g) // 3, (2 * max_b + min_b) // 3),
                    ((max_r + 2 * min_r) // 3, (max_g + 2 * min_g) // 3, (max_b + 2 * min_b) // 3),
                )
                bits = 0
                for idx, (r, g, b) in enumerate(block):
                    best_i = 0
                    best_d = 1 << 30
                    for pi, (pr, pg, pb) in enumerate(pal):
                        dr, dg, db = r - pr, g - pg, b - pb
                        d = dr * dr + dg * dg + db * db
                        if d < best_d:
                            best_d = d
                            best_i = pi
                    bits |= (best_i << (idx * 2))

            out += struct.pack("<HHI", c0, c1, bits)

    stride = (nw // 4) * 8
    return bytes(out), nw, nh, stride


def load_images_from_source(src_path: str):
    items = []
    if os.path.isdir(src_path):
        for root, _, files in os.walk(src_path):
            for fn in files:
                if fn.lower().endswith(IMG_EXTS):
                    full = os.path.join(root, fn)
                    rel = os.path.relpath(full, src_path)
                    items.append((rel, full))
        items.sort(key=lambda x: natural_key(x[0]))
        for rel, full in items:
            with open(full, "rb") as f:
                yield rel, Image.open(BytesIO(f.read()))
    elif zipfile.is_zipfile(src_path):
        with zipfile.ZipFile(src_path, "r") as zf:
            names = [n for n in zf.namelist() if not n.endswith("/") and n.lower().endswith(IMG_EXTS)]
            names.sort(key=natural_key)
            for name in names:
                data = zf.read(name)
                yield name, Image.open(BytesIO(data))
    else:
        raise SystemExit(f"Entrada invalida (use pasta ou .cbz/.zip): {src_path}")


def convert_archive(src_path: str, out_path: str, is_webtoon: bool = False, is_rtl: bool = False,
                    max_w: int = 1280, slice_h: int = 1024, log_cb=None):
    max_w = max(4, max_w & ~3)
    slice_h = max(4, slice_h & ~3)

    slices = []
    logical_idx = 0
    cover_jpeg = b""

    for name, img in load_images_from_source(src_path):
        img = img.convert("RGB")
        if logical_idx == 0 and not cover_jpeg:
            cw, ch = img.size
            crop_h = ch if ch <= cw * 2 else min(ch, (cw * 4) // 3)
            cimg = img.crop((0, 0, cw, crop_h))
            cimg.thumbnail((272, 384), Image.Resampling.LANCZOS)
            bio = BytesIO()
            cimg.save(bio, format="JPEG", quality=92, optimize=True)
            cover_jpeg = bio.getvalue()
        w, h = img.size
        if w > max_w:
            nh = max(4, int(round(h * (max_w / float(w)))))
            img = img.resize((max_w, nh), Image.Resampling.LANCZOS)
            w, h = img.size

        need_slice = is_webtoon or h > 2048 or w > 2048
        if not need_slice:
            payload, pw, ph, stride = encode_dxt1_rgba(img)
            slices.append((logical_idx, 0, pw, ph, stride, payload, 0))
            msg = f"[{logical_idx + 1}] {name}: {pw}x{ph} DXT1 ({len(payload) // 1024} KB)"
        else:
            y = 0
            part = 0
            while y < h:
                sh = min(slice_h, h - y)
                crop = img.crop((0, y, w, y + sh))
                payload, pw, ph, stride = encode_dxt1_rgba(crop)
                sflags = 1 if part > 0 else 0
                slices.append((logical_idx, y, pw, ph, stride, payload, sflags))
                y += sh
                part += 1
            msg = f"[{logical_idx + 1}] {name}: {w}x{h} -> {part} fatias DXT1"

        if log_cb:
            log_cb(msg)
        else:
            print(msg)
        logical_idx += 1

    if not slices:
        raise RuntimeError("Nenhuma imagem encontrada.")

    header_size = 64
    toc_entry_size = 32
    toc_offset = header_size
    thumb_offset = align_up(toc_offset + len(slices) * toc_entry_size, SENT_ALIGN) if cover_jpeg else 0
    thumb_size = len(cover_jpeg)
    cur_off = align_up((thumb_offset + thumb_size) if cover_jpeg else (toc_offset + len(slices) * toc_entry_size), SENT_ALIGN)

    toc_bytes = bytearray()
    payloads = []
    for lpage, sy, pw, ph, stride, payload, sflags in slices:
        toc_bytes += struct.pack(
            "<QIHHIIHBBI",
            cur_off,
            len(payload),
            pw,
            ph,
            stride,
            lpage,
            sy,
            PIX_DXT1,
            sflags,
            0,
        )
        payloads.append((cur_off, payload))
        cur_off = align_up(cur_off + len(payload), SENT_ALIGN)

    hflags = (1 if is_webtoon else 0) | (2 if is_rtl else 0)
    header = struct.pack(
        "<4sHHIIII10I",
        SENT_MAGIC,
        SENT_VERSION,
        hflags,
        logical_idx,
        len(slices),
        toc_offset,
        SENT_ALIGN,
        thumb_offset,
        thumb_size,
        *([0] * 8),
    )

    with open(out_path, "wb") as out_f:
        out_f.write(header)
        out_f.write(toc_bytes)
        if cover_jpeg:
            pos = out_f.tell()
            if pos < thumb_offset:
                out_f.write(b"\x00" * (thumb_offset - pos))
            out_f.write(cover_jpeg)
        for off, payload in payloads:
            pos = out_f.tell()
            if pos < off:
                out_f.write(b"\x00" * (off - pos))
            out_f.write(payload)
        end_pad = align_up(out_f.tell(), SENT_ALIGN) - out_f.tell()
        if end_pad > 0:
            out_f.write(b"\x00" * end_pad)

    total_mb = os.path.getsize(out_path) / (1024.0 * 1024.0)
    done_msg = f"Pronto: {out_path} ({logical_idx} paginas, {len(slices)} fatias, {total_mb:.2f} MB)"
    if log_cb:
        log_cb(done_msg)
    else:
        print("\n" + done_msg)


def launch_gui(initial_input: str = ""):
    import tkinter as tk
    from tkinter import filedialog, messagebox, scrolledtext

    root = tk.Tk()
    root.title("SENTRYps3 - Conversor .SENT (DXT1 RSX)")
    root.geometry("620x440")
    root.configure(bg="#0B0F19")

    in_var = tk.StringVar(value=initial_input)
    out_var = tk.StringVar(value=(os.path.splitext(initial_input.rstrip("\\/"))[0] + ".sent") if initial_input else "")
    wt_var = tk.BooleanVar(value=False)
    rtl_var = tk.BooleanVar(value=True)

    def pick_file():
        p = filedialog.askopenfilename(title="Selecionar CBZ / ZIP", filetypes=[("Arquivos CBZ/ZIP", "*.cbz *.zip"), ("Todos", "*.*")])
        if p:
            in_var.set(p)
            out_var.set(os.path.splitext(p)[0] + ".sent")

    def pick_dir():
        p = filedialog.askdirectory(title="Selecionar Pasta de Imagens")
        if p:
            in_var.set(p)
            out_var.set(p.rstrip("\\/") + ".sent")

    def pick_out():
        p = filedialog.asksaveasfilename(title="Salvar como .sent / .sentr", defaultextension=".sent",
                                         filetypes=[("SENTRY DXT1", "*.sent *.sentr")])
        if p:
            out_var.set(p)

    tk.Label(root, text="SENTRYps3  ·  Conversor Nativo DXT1 (.sent / .sentr)",
             fg="#00E5FF", bg="#0B0F19", font=("Segoe UI", 12, "bold")).pack(pady=(12, 8))

    frm_in = tk.Frame(root, bg="#0B0F19")
    frm_in.pack(fill="x", padx=16, pady=4)
    tk.Label(frm_in, text="Origem (CBZ/Pasta):", fg="#F8FAFC", bg="#0B0F19", width=18, anchor="w").pack(side="left")
    tk.Entry(frm_in, textvariable=in_var, bg="#162033", fg="#F8FAFC", insertbackground="#00E5FF", relief="flat").pack(side="left", fill="x", expand=True, padx=4)
    tk.Button(frm_in, text="CBZ", command=pick_file, bg="#1E293B", fg="#00E5FF", relief="flat", width=6).pack(side="left", padx=2)
    tk.Button(frm_in, text="Pasta", command=pick_dir, bg="#1E293B", fg="#00E5FF", relief="flat", width=6).pack(side="left")

    frm_out = tk.Frame(root, bg="#0B0F19")
    frm_out.pack(fill="x", padx=16, pady=4)
    tk.Label(frm_out, text="Destino (.sent):", fg="#F8FAFC", bg="#0B0F19", width=18, anchor="w").pack(side="left")
    tk.Entry(frm_out, textvariable=out_var, bg="#162033", fg="#F8FAFC", insertbackground="#00E5FF", relief="flat").pack(side="left", fill="x", expand=True, padx=4)
    tk.Button(frm_out, text="Salvar", command=pick_out, bg="#1E293B", fg="#00E5FF", relief="flat", width=13).pack(side="left")

    frm_opt = tk.Frame(root, bg="#0B0F19")
    frm_opt.pack(fill="x", padx=16, pady=8)
    tk.Checkbutton(frm_opt, text="Modo Webtoon (pre-fatiar 1024px sem costura)", variable=wt_var,
                   bg="#0B0F19", fg="#F8FAFC", selectcolor="#162033", activebackground="#0B0F19").pack(side="left", padx=(0, 16))
    tk.Checkbutton(frm_opt, text="Manga RTL (Direita -> Esquerda)", variable=rtl_var,
                   bg="#0B0F19", fg="#F8FAFC", selectcolor="#162033", activebackground="#0B0F19").pack(side="left")

    log_box = scrolledtext.ScrolledText(root, height=13, bg="#07090F", fg="#94A3B8", relief="flat", font=("Consolas", 9))
    log_box.pack(fill="both", expand=True, padx=16, pady=6)

    def log_cb(msg: str):
        root.after(0, lambda: (log_box.insert("end", msg + "\n"), log_box.see("end")))

    btn_run = tk.Button(root, text="CONVERTER PARA .SENT (DXT1)", bg="#00E5FF", fg="#05080F",
                        font=("Segoe UI", 10, "bold"), relief="flat", height=2)
    btn_run.pack(fill="x", padx=16, pady=(2, 12))

    def start_conv():
        src = in_var.get().strip().strip('"')
        dst = out_var.get().strip().strip('"')
        if not src or not dst:
            messagebox.showwarning("Atencao", "Selecione a origem e o destino.")
            return
        btn_run.config(state="disabled", text="Convertendo DXT1...")
        log_box.delete("1.0", "end")

        def worker():
            try:
                convert_archive(src, dst, wt_var.get(), rtl_var.get(), log_cb=log_cb)
                root.after(0, lambda: messagebox.showinfo("Concluido", f"Arquivo gerado:\n{dst}"))
            except Exception as e:
                root.after(0, lambda: messagebox.showerror("Erro", str(e)))
            finally:
                root.after(0, lambda: btn_run.config(state="normal", text="CONVERTER PARA .SENT (DXT1)"))

        threading.Thread(target=worker, daemon=True).start()

    btn_run.config(command=start_conv)
    root.mainloop()


def main():
    if len(sys.argv) == 1:
        launch_gui()
        return

    if len(sys.argv) == 2 and os.path.exists(sys.argv[1]):
        src = sys.argv[1]
        dst = os.path.splitext(src.rstrip("\\/"))[0] + ".sent"
        convert_archive(src, dst)
        return

    ap = argparse.ArgumentParser(description="Converte CBZ/pasta para .sent/.sentr (DXT1 PS3 RSX)")
    ap.add_argument("input", help="Arquivo .cbz/.zip ou pasta de imagens")
    ap.add_argument("output", help="Arquivo de saida (.sent ou .sentr)")
    ap.add_argument("--webtoon", action="store_true", help="Pre-fatia imagens altas em tiras multiplas de 4px")
    ap.add_argument("--rtl", action="store_true", help="Marca leitura padrao Manga (Direita -> Esquerda)")
    ap.add_argument("--max-w", type=int, default=1280, help="Largura maxima (padrao 1280, multiplo de 4)")
    ap.add_argument("--slice-h", type=int, default=1024, help="Altura maxima por fatia (padrao 1024, multiplo de 4)")
    args = ap.parse_args()
    convert_archive(args.input, args.output, args.webtoon, args.rtl, args.max_w, args.slice_h)


if __name__ == "__main__":
    main()
