# PunderWorks DroneCAN ID register

Every PunderWorks data type ID is assigned here, in the same PR that adds its DSDL file. An ID that
has shipped is never reused or renumbered: add a new type instead.

DroneCAN v0 sets aside messages 20000–20999 and services 200–255 for vendor types. PunderWorks uses
only the parts of those ranges that the upstream
[DroneCAN DSDL repository](https://github.com/dronecan/DSDL) doesn't, so PunderWorks boards can
share a bus with third-party DroneCAN gear.

## Blocks

| Family | Namespace | Messages | Services |
|---|---|---|---|
| Power (DroidPowerSense) | `punderworks.power` | 20600–20619 | 218–223 |
| Common protocol | `punderworks.protocol` | 20620–20639 | 224–227 |
| Serial (DroidCANBridge) | `punderworks.serial` | 20640–20659 | 228–231 |
| Text commands | `punderworks.command` | 20660–20679 | 232–233 |
| Body controller | `punderworks.body` | 20680–20699 | 234–235 |
| Wireless (WirelessCAN) | `punderworks.wireless` | 20700–20719 | 236–237 |
| Reserved for new families | | 20720–20789, 20800–20999 | 200–209, 238–239, 243–255 |

A family that fills its block gets a second block from the reserved ranges, recorded here.

## Assigned

| ID | Kind | Type | Signature | Since |
|---|---|---|---|---|
| 20600 | Message | `punderworks.power.Event` | `0x50A52C45A5503BD1` | DroidPowerSense v1 |
| 20601 | Message | `punderworks.power.BoardStatus` | `0x1B0A60DB071677B7` | DroidPowerSense v1 |
| 220 | Service | `punderworks.power.Command` | `0x53372AA63BFFA665` | DroidPowerSense v1 |
| 221 | Service | `punderworks.power.GetBatteryPreset` | `0xEED447E0DF4DCAB3` | DroidPowerSense v1 |

These four are frozen: DroidPowerSense boards using them are already built.

## Used upstream (avoid)

From DSDL commit `a63c1cb6dc49d3950797f4eb61661f8f9677c0c2`, the commit PunderCAN's generator pins.

- **Messages:** 20000–20007, 20009–20013, 20020, 20030–20035, 20050–20052, 20100, 20200, 20300,
  20305, 20306, 20402, 20407, 20500, 20554, 20790, 21910.
- **Services:** 210–217, 240–242.

Recheck this list when the DSDL pin moves.
