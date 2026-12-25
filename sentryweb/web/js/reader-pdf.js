// Client-side PDF.js Renderer (100% offline from /vendor/pdf.min.mjs + HTTP Byte-Range)

import { api } from './api.js';

let pdfjsLibPromise = null;

async function getPdfJs() {
  if (!pdfjsLibPromise) {
    pdfjsLibPromise = import('/vendor/pdf.min.mjs').then((lib) => {
      lib.GlobalWorkerOptions.workerSrc = '/vendor/pdf.worker.min.mjs';
      return lib;
    });
  }
  return pdfjsLibPromise;
}

export class PdfReaderController {
  constructor(chapterId, rawUrl, hasCover) {
    this.chapterId = chapterId;
    this.rawUrl = rawUrl;
    this.hasCover = hasCover;
    this.pdfDoc = null;
    this.renderTask = null;
  }

  async load() {
    const pdfjsLib = await getPdfJs();
    const loadingTask = pdfjsLib.getDocument({
      url: this.rawUrl,
      rangeChunkSize: 65536,
      disableAutoFetch: true,
      disableStream: true,
    });
    this.pdfDoc = await loadingTask.promise;

    // Upload page-1 thumbnail once if server has no cover yet
    if (!this.hasCover) {
      this.generateAndUploadCover().catch(() => {});
    }

    return this.pdfDoc.numPages;
  }

  async renderPageToCanvas(pageIndex0, canvas, containerW, containerH, autoCrop = false) {
    if (!this.pdfDoc) return;
    if (this.renderTask) {
      try { this.renderTask.cancel(); } catch {}
      this.renderTask = null;
    }

    const pageNum = Math.min(Math.max(1, pageIndex0 + 1), this.pdfDoc.numPages);
    const page = await this.pdfDoc.getPage(pageNum);

    const unscaled = page.getViewport({ scale: 1 });
    const dpr = Math.min(window.devicePixelRatio || 1, 2);
    const availW = Math.max(300, containerW || window.innerWidth);
    const availH = Math.max(300, containerH || window.innerHeight);

    const scaleFit = Math.min(availW / unscaled.width, availH / unscaled.height);
    const viewport = page.getViewport({ scale: Math.max(0.5, scaleFit * dpr) });

    canvas.width = Math.floor(viewport.width);
    canvas.height = Math.floor(viewport.height);
    canvas.style.width = `${Math.floor(viewport.width / dpr)}px`;
    canvas.style.height = `${Math.floor(viewport.height / dpr)}px`;

    const ctx = canvas.getContext('2d', { alpha: false });
    ctx.fillStyle = '#000000';
    ctx.fillRect(0, 0, canvas.width, canvas.height);

    this.renderTask = page.render({ canvasContext: ctx, viewport });
    try {
      await this.renderTask.promise;
    } catch (e) {
      if (e?.name !== 'RenderingCancelledException') throw e;
      return;
    } finally {
      this.renderTask = null;
    }

    if (autoCrop) {
      cropCanvasMargins(canvas);
    }
  }

  async generateAndUploadCover() {
    if (!this.pdfDoc) return;
    const page = await this.pdfDoc.getPage(1);
    const vp1 = page.getViewport({ scale: 1 });
    const scale = 320 / vp1.width;
    const vp = page.getViewport({ scale });
    const off = document.createElement('canvas');
    off.width = Math.floor(vp.width);
    off.height = Math.floor(vp.height);
    const ctx = off.getContext('2d', { alpha: false });
    ctx.fillStyle = '#ffffff';
    ctx.fillRect(0, 0, off.width, off.height);
    await page.render({ canvasContext: ctx, viewport: vp }).promise;

    const blob = await new Promise((resolve) => off.toBlob(resolve, 'image/jpeg', 0.82));
    if (blob) {
      await api.uploadChapterCover(this.chapterId, blob);
      this.hasCover = true;
    }
  }

  destroy() {
    if (this.renderTask) {
      try { this.renderTask.cancel(); } catch {}
    }
    if (this.pdfDoc) {
      try { this.pdfDoc.destroy(); } catch {}
      this.pdfDoc = null;
    }
  }
}

// Client-side Auto-Crop for Canvas (trims uniform light/dark margins)
export function cropCanvasMargins(canvas) {
  const ctx = canvas.getContext('2d');
  const { width: w, height: h } = canvas;
  if (w < 60 || h < 60) return;

  const imgData = ctx.getImageData(0, 0, w, h).data;
  // Sample corner color as background reference
  const bgR = imgData[0], bgG = imgData[1], bgB = imgData[2];
  const tol = 28;
  const isBg = (x, y) => {
    const i = (y * w + x) * 4;
    return Math.abs(imgData[i] - bgR) < tol &&
           Math.abs(imgData[i + 1] - bgG) < tol &&
           Math.abs(imgData[i + 2] - bgB) < tol;
  };

  const step = 4;
  let top = 0, bottom = h - 1, left = 0, right = w - 1;

  outerTop: for (; top < h * 0.25; top += 2) {
    for (let x = 0; x < w; x += step) if (!isBg(x, top)) break outerTop;
  }
  outerBot: for (; bottom > h * 0.75; bottom -= 2) {
    for (let x = 0; x < w; x += step) if (!isBg(x, bottom)) break outerBot;
  }
  outerLeft: for (; left < w * 0.25; left += 2) {
    for (let y = top; y <= bottom; y += step) if (!isBg(left, y)) break outerLeft;
  }
  outerRight: for (; right > w * 0.75; right -= 2) {
    for (let y = top; y <= bottom; y += step) if (!isBg(right, y)) break outerRight;
  }

  const pad = 8;
  top = Math.max(0, top - pad);
  left = Math.max(0, left - pad);
  bottom = Math.min(h - 1, bottom + pad);
  right = Math.min(w - 1, right + pad);

  const cw = right - left + 1;
  const ch = bottom - top + 1;
  if (cw < w * 0.4 || ch < h * 0.4 || (cw >= w - 10 && ch >= h - 10)) return;

  const tmp = document.createElement('canvas');
  tmp.width = cw;
  tmp.height = ch;
  tmp.getContext('2d').drawImage(canvas, left, top, cw, ch, 0, 0, cw, ch);

  canvas.width = cw;
  canvas.height = ch;
  canvas.getContext('2d').drawImage(tmp, 0, 0);
}
