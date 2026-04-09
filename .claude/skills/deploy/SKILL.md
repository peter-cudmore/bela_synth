---
name: deploy
description: Build and deploy the BELA synth engine and/or webapp to the Bela hardware
---

Build and deploy components of the BELA bass synth to the Bela board.

**Repo root:** `C:\projects\bass_synth`  
**Bela host:** `192.168.1.21`  
**Bela user:** `root`

## Arguments

`/deploy` — build and deploy both engine and webapp  
`/deploy engine` — build and deploy the synth engine only  
`/deploy webapp` — build and deploy the webapp only  

## Engine build + deploy

Build in WSL, deploy via scp from Windows:

```
# Build (run in WSL)
wsl bash -c "cd /mnt/c/projects/bass_synth && cmake --build build -j 4 2>&1"

# Deploy binary
scp C:/projects/bass_synth/build/bass_synth root@192.168.1.21:/root/bass_synth/bass_synth
```

If the cmake build directory doesn't exist yet, configure first:
```
wsl bash -c "cd /mnt/c/projects/bass_synth && cmake -B build -DCMAKE_TOOLCHAIN_FILE=cmake/bela-toolchain.cmake -DCMAKE_BUILD_TYPE=Release 2>&1"
```

## Webapp build + deploy

Build with pnpm from the `webapp/` subdirectory, then scp the dist:

```
# Build (run from repo root in Bash)
cd C:/projects/bass_synth/webapp && npx pnpm --filter @bela/webapp run build 2>&1

# Deploy dist
scp -r C:/projects/bass_synth/webapp/packages/webapp/dist/* root@192.168.1.21:/root/bass_synth/webapp/
```

Ensure the remote directory exists first:
```
ssh root@192.168.1.21 "mkdir -p /root/bass_synth/webapp"
```

## Instructions

1. Determine which components to build from `$ARGUMENTS` (default: both).
2. Run the relevant build commands using the Bash tool. Report build output clearly.
3. On build success, run the deploy commands.
4. On build failure, show the error and stop — do not deploy a broken artifact.
5. After a successful deploy, confirm what was deployed and to which host.
