# DS1Edit Documentation

DS1Edit is a level editor for Diablo II, allowing creation and modification of game maps (.ds1 files). Built with Allegro 5 for GPU-accelerated rendering. It continues Paul Siramy's `win_ds1edit` (2002-2011): the user guides below are his original documentation, and [NOTICE](../NOTICE) records the provenance of the code.

## Documentation Index

### Build and Setup
- **[Main README](../README.md)** - Project overview and quick start
- **[Building](../BUILDING.md)** - Build prerequisites and instructions
- **[Project Structure](../docs/structure.md)** - Directory layout and architecture

### User Guides (by Paul Siramy)
- **[Getting Started](getting-started/)** - First steps with DS1Edit
- **[Basic Tutorials](tutorials/)** - Step-by-step map editing guide
- **[Advanced Guides](guides/)** - Adding monsters, objects, and more

### Preserved Originals
- **[Paul Siramy's original documentation](preservation/)** - his ds1edit site,
  archived byte for byte. The Markdown guides above are converted from these;
  the originals are authoritative.

### Technical Reference
- **[API Reference](reference/api.md)** - Command-line and configuration reference
- **[DS1/Maze Format](reference/maze-and-ds1.md)** - File format specifications and maze generation
- **[Troubleshooting](reference/troubleshooting.md)** - Common issues and solutions
- **[COF Pipeline](guides/cof-pipeline-1.13c.md)** - COF animation pipeline, reverse-engineered from the 1.13c DLLs

### Design Plans
- Plans in [plans/](plans/) record the design reasoning behind shipped
  features -- MPQ integration, character composition, export presets and
  progress. Kept for intent, not maintained as current documentation.

## Quick Reference

### Command Line
```bash
cd bin

# Single DS1 file
ds1edit.exe <file.ds1> <LvlTypes.txt ID> <LvlPrest.txt DEF>

# Multiple DS1 files via INI
ds1edit.exe <file.ini>

# Headless screenshot
ds1edit.exe <file.ds1> <ID> <DEF> --headless output.png
```
