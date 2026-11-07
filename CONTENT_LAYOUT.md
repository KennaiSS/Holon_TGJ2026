# Content layout

| Folder | Contents |
| --- | --- |
| `Art/Characters` | Fish meshes, animations, school materials, enemy materials, and the retained mannequin assets |
| `Art/Environment` | Environment meshes, materials, textures, and terrain assets |
| `Art/VFX` | School, enemy, underwater, cursor, screen, and bubble effects |
| `Art/UI` | Game widgets and the MagneticDrawing font |
| `Art/Cinematics` | Opening, enemy-reveal, and ending sequences |
| `Art/References` | Level reference pictures and their materials |
| `Gameplay/Core` | `BP_FishGameMode` |
| `Gameplay/Fish` | `BP_FishLeader` and `BP_RecruitableFish` |
| `Gameplay/Enemies` | `BP_EnemySmall`, `BP_EnemyCharge`, and `BP_EnemyWhale` |
| `Gameplay/LevelFlow` | `BP_LevelStart` and `BP_LevelEnd` |
| `Gameplay/Stages` | Stage-specific flow and exit Blueprints |
| `Maps/Stages` | `L_Stage_01`, `L_Stage_02`, `L_Stage_03`, and `L_Stage_04` |
| `Maps/Tests` | Fish-school test map |
| `Maps/Demos` | Imported screen-effect and bubble demonstration maps |
| `Prototypes` | Blockout assets, the enemy test floor, and retained experiments |

The placed exits connect Stage 1 → Stage 2 → Stage 3 → Stage 4. Stage 4 keeps its existing finale. Stage 1 keeps its existing opening and tutorial.

Formation controls are 1 for line, 2 for streamlined, and 3 for defense. Enemy test controls are disabled by default. On-screen debug messages are disabled in the project configuration.

The UI uses `Art/UI/Fonts/MagneticDrawing_Font`, backed by the imported `MagneticDrawing` font face. Text sizes and widget layout are preserved.

Asset paths in C++ and project configuration match this layout. Rebuild `HolonEditor` after pulling C++ changes before opening the editor.
