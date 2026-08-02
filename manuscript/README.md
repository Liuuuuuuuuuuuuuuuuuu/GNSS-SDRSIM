# CCISA manuscript

Files:

- `ccisa_gnss_sdrsim.tex`: journal-formatted source with author placeholders.
- `ccisa_gnss_sdrsim.pdf`: compiled manuscript.
- `analysis/journal_style_analysis.md`: official rules and 2020–2026 article analysis.
- `analysis/article_metrics.csv`: per-article measurements.
- `analysis/archive_summary.json`: aggregate statistics.
- `tools/analyze_ccisa_archive.py`: reproducible archive analyzer.
- `Makefile`: reproducible analysis, build, and layout checks.
- `SUBMISSION_CHECKLIST.md`: author, format, evidence, RF, and release checklist.

Build:

```bash
make analysis
make check
```

The manuscript deliberately omits performance and real-world RF claims that
are not supported by traceable raw data in the repository.

Evidence boundary as of 2026-07-27:

- clean build, unit/source checks, sanitizers, GPU detection, and CUDA allocation
  smoke test are reproducible;
- UHD is installed, but the current environment lacks `usrp_b200_fw.hex` and
  enumerates no B200-series device;
- B210 RF readiness, raw IQ quality, PVT accuracy, Remote ID hardware behavior,
  and conducted RF results remain external acceptance items.

The archive analysis describes accepted/published articles. The archive does
not contain anonymous reviewer reports or rejected papers, so statements about
reviewer preference are explicitly presented as inference rather than fact.
