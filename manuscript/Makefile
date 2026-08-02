TEX := ccisa_gnss_sdrsim.tex
PDF := ccisa_gnss_sdrsim.pdf
BUILD_DIR := build

.PHONY: all analysis check clean

all: $(PDF)

$(PDF): $(TEX)
	mkdir -p $(BUILD_DIR)
	latexmk -xelatex -interaction=nonstopmode -halt-on-error \
		-outdir=$(BUILD_DIR) $(TEX)
	cp $(BUILD_DIR)/$(PDF) $(PDF)

analysis:
	python3 tools/analyze_ccisa_archive.py

check: $(PDF)
	@pdfinfo $(PDF) | grep -q '^Page size:.*A4'
	@! grep -Eq '(^!|LaTeX Error|Undefined control sequence|Missing character|Overfull \\hbox|Overfull \\vbox)' \
		$(BUILD_DIR)/ccisa_gnss_sdrsim.log
	@echo "[manuscript-check] PASS"

clean:
	latexmk -C -outdir=$(BUILD_DIR) $(TEX)
	rm -rf $(BUILD_DIR)
