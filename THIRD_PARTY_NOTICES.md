# Third-party notices

GNSS-SDRSIM builds against or interoperates with third-party projects and
services. Their names do not imply endorsement. Each item remains governed by
its own license or terms.

## Project foundation

This project is derived in substantial part from
[BDS-SDRSIM](https://github.com/Liuuuuuuuuuuuuuuuuuu/BDS-SDRSIM), an
MIT-licensed BeiDou B1I baseband simulator. The original 2025 MIT copyright
and permission notice are retained in `LICENSE`; project lineage is recorded
in `NOTICE`.

## Dependencies, data, and services

| Component/service | Role | Upstream terms to review |
|---|---|---|
| NVIDIA CUDA Toolkit/runtime | GPU compilation and execution | NVIDIA CUDA Toolkit EULA |
| Qt | GUI and networking | Qt licensing (LGPL/GPL/commercial, depending on use) |
| Ettus UHD | USRP host interface | UHD repository license |
| BlueZ | Bluetooth HCI | BlueZ repository license |
| OpenStreetMap tiles/data | Map display | ODbL, attribution and tile usage policy |
| Nominatim | Geocoding | Nominatim usage policy and OSM attribution |
| OSRM | Route service/client protocol | OSRM license and endpoint policy |
| Natural Earth data | Bundled land shapefile | Natural Earth terms/public-domain notice |

The repository also contains font files under `fonts/` and prebuilt executables
under `bin/`. Their provenance and redistribution permissions have not been
established by the documentation added in this branch. Do not redistribute
those files or a package containing them until the repository owner has
verified and recorded the applicable license for each file.

This file is informational and is not a substitute for the actual upstream
license text or legal advice.
