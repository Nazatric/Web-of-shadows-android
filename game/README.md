# Game files

Put the Xbox 360 version's files here, with `default.xex` at the top level:

```
game/
  default.xex          <- Spider-Man: Web of Shadows (Xbox 360), Title ID 41560815
  <the rest of the disc's files and folders>
```

Everything in this folder is ignored by git (`.gitignore`) and is never uploaded by the CI: the
build recompiles `default.xex` locally, and on GitHub only from an encrypted archive the owner
uploads themselves (BUILDING.md, "Providing the game files to CI").

On Android the same folder goes to `/storage/emulated/0/WoS` on the device.
