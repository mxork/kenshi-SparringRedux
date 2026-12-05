# Sparring Redux

A Kenshi plugin for [RE_Kenshi](https://github.com/BFrizzleFoShizzle/RE_Kenshi)
that lets your characters spar with each other.

It's a drop-in replacement for [Sparring 切磋](https://steamcommunity.com/sharedfiles/filedetails/?id=3776308916),
but with new features, like group spars and ranged combat (including turrets! and animals!).
The idea and the original design are its author's and this mod is not affiliated with them.
I couldn't find a link to the source for the original, so this is a from-scratch reimplementation.
Big thanks to the original author [Lingyang crow](https://steamcommunity.com/profiles/76561199020076698).

I am a programmer and I've written mods the old-fashioned way, but this was mostly written with Claude.
I still test and vet the design manually, so feel free to blast any decisions I made knowing there's
an (in)competent human to blame.

**[Steam](https://steamcommunity.com/sharedfiles/filedetails/?id=3848953368)**

## Requirements

- Kenshi 1.0.65
- [RE_Kenshi](https://github.com/BFrizzleFoShizzle/RE_Kenshi)

Do not enable this together with the original Sparring mod.

You may want to use it with my add-on mod [Sparring XP
Limit](https://steamcommunity.com/sharedfiles/filedetails/?id=3848240741)
([source](https://github.com/mxork/kenshi-SparringXPLimit)) which limits the XP
gained from sparring.

## Features

- **Real combat.** It's 99% normal Kenshi combat. Gain XP and take damage just
  like a real fight.
- **Pairs and groups.** Select several characters and press the small **Spar**
  button by the squad panel for a free-for-all. Or select a character,
  right-click a squadmate and choose **Spar** for a one-on-one. Right-click
  someone already sparring and choose **Join spar** to join in.
- **Ranged.** Everyone fights with their own loadout: crossbows, melee or both.
  A shooter who is closed on or runs out of bolts changes to melee. A character
  already on a turret when the spar starts keeps using it.
- **Ending.** A fighter who is knocked out drops out and the rest carry on. So
  does one you give a move order or halt, one who attacks somebody outside the
  spar, or one who stops fighting for a few seconds. An attack on a sparrer by
  an outsider ends the spar.
- **Everyone else stays out.** Allies, guards and squadmates do not step in,
  and sparring costs no faction relations or bounties. Factions already at war
  with you, or holding a bounty on a fighter, behave as usual.
- A yellow **S** marks the portraits of those sparring, and sparrers
  occasionally say something, using lines from the game's own dialogue.
- **Config.** There's tweaks and toggles for just about everything I could
  think of. Decent defaults, but disable anything you find annoying.
- **Sparring is not safe.** Damage between sparrers is reduced (to half by
  default), but nobody is healed: characters can lose limbs and die. Stray
  bolts can hit bystanders. Set a health limit if you want fighters to stop
  early. Passive characters do not spar, nor do those knocked out or at the
  health limit. Personally, I think it's very Kenshi for someone to lose a limb
  in a training accident.

## Limitations

- **Saving.** Save and reload does not preserve sparring state. Spars are not
  interrupted by saving, but reloading will leave everyone out of combat. Too
  delicate to get the behavior correct, too easy to corrupt a save if the mod
  version changes or is disabled.
- **Free-for-all only.** No teams.
- **Turrets.** A gunner must be on the turret before the spar starts. If melee
  fighters cannot reach them, they may drop out, ending the spar.
- **Guards.** One pursuing a sparrer for a crime without a bounty may ignore
  them until the spar ends.
- **Micro.** Most direct orders to a sparrer will pull them out of the spar,
  shift-clicking included.
- **Testing.** Tested with the Steam release of Kenshi 1.0.65, on Linux under
  Proton. I run Arch, by the way.

## Settings

Options, MODS tab, **Sparring settings**:

| setting | default |
| --- | --- |
| Enable sparring | on |
| Spar button in the right-click menu | on |
| Group spar button | on |
| Portrait sparring indicator | on |
| Sparring dialog | on |
| Debug logging (sparring activity, to `RE_Kenshi_log.txt`) | off |
| Damage between sparrers | 50% |
| Stop at health limit (worst body part, as a share of its maximum) | off |
| Allowed time not fighting | 3 s |
| Group button position | Lower right, above the squad panel |

They are saved to `settings.ini` in the mod's folder.

## Feedback

Leave me a comment on the Steam workshop if you love it or if something is broken. If I see people care,
I'll put some time into making sure version updates are handled automatically.

If you can, turn on debug logging in the settings menu, and include the relevant lines in a bug report.
Lines should look like this:

```
98.136 SparringRedux: SPAR {"e":"state", ...}
```

## Building

`./build.sh` builds on Linux with the Visual C++ 2010 x64 compiler running under
Wine, and copies the DLL into `mod/`, the folder to install
(`tools/install.sh`). It expects a toolchain directory
(default `~/.local/share/kenshi-toolchain`, override with `TOOLCHAIN=`):

- `msroot/`: the VC++ 2010 compiler, headers and libraries unpacked from the
  Windows SDK 7.1
- `deps/`: [KenshiLib_Examples_deps](https://github.com/BFrizzleFoShizzle/KenshiLib_Examples_deps),
  providing KenshiLib and Boost 1.60.0
- `wineprefix/`: a Wine prefix for the compiler

`tests/run.sh` runs the tests that need no game. With "Debug logging" on,
`tests/check_log.py <log>` checks the rules against what happened in a run.
`TRACE=1 ./build.sh` adds the traces used to investigate the game's behaviour.

Source: <https://github.com/mxork/kenshi-SparringRedux>

## License

[GPLv3](LICENSE).
