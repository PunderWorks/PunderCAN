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
| Audio (Amidala) | `punderworks.audio` | 20720–20739 | 238–239 |
| Capabilities API (CAPI) | `punderworks.capi` | 20740–20759 | 243–244 |
| Reserved for new families | | 20760–20789, 20800–20999 | 200–209, 245–255 |

A family that fills its block gets a second block from the reserved ranges, recorded here.

## Assigned

| ID | Kind | Type | Signature | Since |
|---|---|---|---|---|
| 20600 | Message | `punderworks.power.Event` | `0x50A52C45A5503BD1` | DroidPowerSense v1 |
| 20601 | Message | `punderworks.power.BoardStatus` | `0x1B0A60DB071677B7` | DroidPowerSense v1 |
| 220 | Service | `punderworks.power.Command` | `0x53372AA63BFFA665` | DroidPowerSense v1 |
| 221 | Service | `punderworks.power.GetBatteryPreset` | `0xEED447E0DF4DCAB3` | DroidPowerSense v1 |
| 238 | Service | `punderworks.audio.Play` | `0xB06E55E88BB7A66A` | Amidala v2.0 |
| 239 | Service | `punderworks.audio.Control` | `0x6CE173E7B4A83053` | Amidala v2.0 |
| 20720 | Message | `punderworks.audio.Status` | `0x5A782DB617B8875E` | Amidala v2.0 |
| 20620 | Message | `punderworks.protocol.Safety` | `0xF720969DBB10C336` | PunderCAN v0.3 |
| 232 | Service | `punderworks.command.Text` | `0x8A44332CDE1B1050` | PunderCAN v0.3 |
| 20640 | Message | `punderworks.serial.Data` | `0x153BB66E14A5A226` | PunderCAN v0.3 |
| 20641 | Message | `punderworks.serial.Credit` | `0x7C83E040E66E3D92` | PunderCAN v0.3 |
| 228 | Service | `punderworks.serial.Configure` | `0xB50B1A20DAA6CC1B` | PunderCAN v0.3 |
| 243 | Service | `punderworks.capi.Exchange` | `0x09E325B64DB7F950` | PunderCAN v0.4 |
| 229 | Service | `punderworks.serial.GetPortInfo` | `0x9D0ABEB04D1E4DD4` | PunderCAN v0.5 |
| 20700 | Message | `punderworks.wireless.LinkStatus` | `0x93741448FD1375F5` | PunderCAN v0.7 |

These four are frozen: DroidPowerSense boards using them are already built.

## Used upstream (avoid)

From DSDL commit `a63c1cb6dc49d3950797f4eb61661f8f9677c0c2`, the commit PunderCAN's generator pins.

- **Messages:** 20000–20007, 20009–20013, 20020, 20030–20035, 20050–20052, 20100, 20200, 20300,
  20305, 20306, 20402, 20407, 20500, 20554, 20790, 21910.
- **Services:** 210–217, 240–242.

Recheck this list when the DSDL pin moves.
