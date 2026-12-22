# Unity's Play button on a Rift S (Kubuntu, SteamVR)

Not tried on a real headset yet. This is the first test, so start with a new, empty project and not with a game you care about.

## Before you start

- **Unity 6.** Check a project in Unity Hub (it lists the version) or in `ProjectSettings/ProjectVersion.txt`. It has to start with `6000`.
- **A copy, if the project is older.** Opening it in Unity 6 converts it, and that can't be undone. Copy the folder first.
- **Not Meta's scripts.** Meta's own VR scripts get no data with this. To check a project, run this inside its folder. Any result means that scene or script needs an XR Origin instead:

  ```sh
  grep -rlE "OVRCameraRig|OVRInput|OVRManager" Assets --include=*.cs --include=*.unity --include=*.prefab
  ```

- **Unity Hub from Unity's own Linux package**, not the Flatpak. The Flatpak can't reach SteamVR.
- SteamVR already works with the headset.

## Set it up, once per project

1. In Unity Hub, make a new project from the **VR** template with Unity 6.
2. Open **Window > Package Manager**, press **+**, choose **Install package from tarball** (some versions say **Add**) and pick `com.tyroonis.xr.linuxopenxr-0.3.4-rifts.1.tgz`. "Package is not signed" is only a warning. Don't use **Install package from git URL**, because that gives the original version without SteamVR. Keep the file where it is, because the project points to it.
3. The **LinuxXR Setup** window opens. If it doesn't, use **Window > XR > LinuxXR Setup**.
4. Press **Enable LinuxXR**, and **Disable them on this tab** if it shows up.
5. Press **Restart Unity for SteamVR**. Unity closes and opens again by itself.

## Play

1. Start SteamVR and wait until the headset is ready.
2. Press **Play** in Unity.
3. Stop Play **before** you close SteamVR. SteamVR may close programs that are still using it, and that would be Unity with anything you haven't saved.

When you open the project from Unity Hub, VR stays off until you press **Restart Unity for SteamVR** again. To skip that, close Unity Hub completely and start it like this:

```sh
LINUXXR_STEAMVR=1 unityhub
```

## If something is wrong

| What you see | What to do |
|---|---|
| "Unity was not started for SteamVR" | Press **Restart Unity for SteamVR** in the setup window |
| "SteamVR is not running" | Start SteamVR, then press Play again |
| "SteamVR did not answer within 15 s" | Restart SteamVR and Unity |
| Picture upside down | Start Unity Hub with `LINUXXR_FLIP_Y=1 LINUXXR_STEAMVR=1 unityhub` |
| Frozen picture | Start Unity Hub with `LINUXXR_DIRECT_SUBMIT=1 LINUXXR_STEAMVR=1 unityhub` |
| Stutter | Lower **Render Scale** in Project Settings > XR Plug-in Management > LinuxXR |
| Anything else | **Window > XR > LinuxXR Status > Create issue report**, and keep the file from the project's `Logs` folder |

If Unity crashes, keep `~/.config/unity3d/Editor-prev.log`, `~/.cache/linuxxr/linuxxr.log` and the newest logs in `~/.local/share/Steam/logs` (`vrserver.txt`, and the ones starting with `vrclient_Unity`).

## Take it out again

Remove **LinuxXR-Rift-S** in the Package Manager, delete `Assets/LinuxXR`, and run:

```sh
rm ~/.local/share/linuxxr/libVkLayer_linuxxr_steamvr.so ~/.local/share/vulkan/implicit_layer.d/linuxxr_steamvr.json
```
