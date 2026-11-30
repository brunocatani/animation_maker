# Animation Maker

An offline viewer and authoring tool for the animations of Fallout 4 world objects: doors, switches, refrigerators, cryopods and the like. It plays the sequences a model holds, shows the model's collision, generates replacement collision hulls, and places the hand grab points that ROCK Interactive Objects imports.

**A personal tool.** The author will not release it on Nexus Mods, so do not expect it there: what is in this repository is all that is provided, with no packaged release and no support, and you use it at your own risk.

## What it does

- Catalogs the game's animated models and plays their embedded sequences, with scrubbing in both directions.
- Shows the vanilla collision of a model and builds convex replacement hulls for it.
- Places and poses grab points in the 3D view with a gizmo, from a library of ready hand poses.
- Runs a physics test of a door or control against the hand, using ROCK Interactive Objects' own sources.
- Exposes the same document to an MCP server (`mcp/server.py`), so an agent and a person edit one session.

No game files are in this repository. The tool reads them from your own installation.

## Building and running

It is a Windows Qt application built with CMake and Ninja. [AGENTS.md](AGENTS.md) lists what the build needs: a NifSkope source checkout, Qt from MSYS2 UCRT64, and the Reload Maker, ROCK and ROCK Interactive Objects sources, each named in your own `CMakeUserPresets.json`, plus the environment variables the application reads at runtime.

```powershell
cmake --preset custom-fast
cmake --build build-fast
.\AnimationMaker.cmd
```

## Credits

- The **NifSkope team**, whose NIF model, renderer and controller code this tool builds on.
- The **Qt Project**.

## License

[Personal Mod License](LICENSE). You may reuse its code in your own mods and tools; you may not release it or bundle it into your own mod, mod list or pack without the author's explicit permission. Code built from NifSkope stays under NifSkope's own license.
