package natural

import (
	"sort"
	"testing"
)

func TestNaturalOrder(t *testing.T) {
	input := []string{"Cap 10", "Cap 2", "Cap 1", "Cap 10.5", "Cap 10.2", "Cap 20", "cap 3"}
	sort.Slice(input, func(i, j int) bool { return Less(input[i], input[j]) })

	want := []string{"Cap 1", "Cap 2", "cap 3", "Cap 10", "Cap 10.2", "Cap 10.5", "Cap 20"}
	for i := range want {
		if input[i] != want[i] {
			t.Fatalf("pos %d: got %q, want %q (full: %v)", i, input[i], want[i], input)
		}
	}
}

func TestHiddenAndImageDetection(t *testing.T) {
	if !IsHiddenPath("__MACOSX/._01.jpg") {
		t.Fatal("expected __MACOSX to be hidden")
	}
	if !IsHiddenPath("folder/.DS_Store") || !IsHiddenPath("Thumbs.db") {
		t.Fatal("expected system junk to be hidden")
	}
	if !IsImageFile("001.webp") || !IsImageFile("cover.JPG") || !IsImageFile("002.avif") || !IsImageFile("003.jxl") {
		t.Fatal("expected webp/JPG/avif/jxl to be valid images")
	}
	if IsImageFile("__MACOSX/001.jpg") {
		t.Fatal("expected hidden image to be ignored")
	}
	if DetectArchiveFormat("vol01.cbz") != "CBZ" || DetectArchiveFormat("vol02.cbr") != "CBR" ||
		DetectArchiveFormat("book.epub") != "EPUB" || DetectArchiveFormat("book.mobi") != "MOBI" ||
		DetectArchiveFormat("book.prc") != "MOBI" || DetectArchiveFormat("book.azw") != "MOBI" ||
		DetectArchiveFormat("doc.pdf") != "PDF" {
		t.Fatal("format detection mismatch")
	}
}
