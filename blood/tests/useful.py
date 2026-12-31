"""Ten questions with their right answers and two that have none, asked of a small library that never changes.

What counts as right was written down before the answers were looked at. A right one belongs in the first five."""
import re
from pathlib import Path
import sys
import tempfile
import time
import wave

from catalog import cli
from fixtures import png

MESH = "o Thing\nv {0} 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n"
PACKS = {
    "Medieval Village": {"OBJ": "Chest_Wood Chest_Wood_Open Chest_Iron Barrel_Wood Barrel_Stack Door_Wood_Round Door_Iron_Gate "
                         "House_Small House_Large Roof_Straw Wall_Stone Wall_Stone_Corner Wall_Stone_Mossy Wall_Wood Fence_Wood "
                         "Well Cart Market_Stall Bench_Wood Table_Wood Bucket Torch_Wall Lantern Sign_Tavern Tower_Watch"},
    "Sci-Fi Station": {"OBJ": "Corridor_Straight Corridor_Corner Door_Sliding Door_Airlock Wall_Panel_01 Wall_Panel_02 Crate_Cargo "
                       "Console_Desk Chair_Pilot Antenna Generator Light_Ceiling Window_Round Pipe_Straight Pipe_Bend Locker"},
    "Street Traffic": {"OBJ": "Bus Car_Police Car_Red Truck Traffic_Light Bicycle"},
    "Space Fighters": {"OBJ": "Fighter_Red Fighter_Blue Bomber_Heavy Frigate Asteroid_01 Asteroid_02 Asteroid_03 Missile Turret_Dual"},
    "Nature Low Poly": {"OBJ": "Tree_Pine Tree_Oak Tree_Dead Bush_Berry Bush_Round Rock_Large Rock_Small Rock_Moss Grass_Tuft Grass_Tall "
                        "Flower_Red Flower_Yellow Mushroom_Red Mushroom_Brown Log_Fallen Stump Cliff_Tall Reeds Lily_Pad"},
    "Monsters Animated": {"OBJ": "Zombie_Walk Zombie_Idle Skeleton_Archer Skeleton_Warrior Slime_Green Bat_Fly Spider_Giant Ghost Dragon_Small Orc_Brute"},
    "Harvest Farm Sprites": {"PNG": "crop_carrot_1 crop_carrot_2 crop_wheat_1 crop_wheat_2 crop_tomato_1 crop_pumpkin_1 cow_idle cow_walk "
                             "chicken_idle chicken_walk sheep_idle fence_wood barn_red watering_can hoe seed_bag scarecrow tilled_soil"},
    "Pixel Dungeon Tiles": {"PNG": "floor_stone_1 floor_stone_2 wall_brick_1 wall_brick_2 door_closed door_open chest_closed chest_open "
                            "stairs_down torch_1 torch_2 spikes lever potion_red potion_blue key_gold coin_gold skull heart_full heart_empty"},
    "Fantasy Interface": {"PNG": "button_brown button_brown_pressed button_grey panel_parchment panel_wood bar_health bar_mana slot_item "
                          "cursor_sword checkbox_on checkbox_off arrow_left arrow_right frame_portrait icon_shield icon_potion"},
    "Casual Interface": {"PNG": "blue_button00 blue_button01 blue_panel green_button00 green_panel red_cross yellow_tick slider_horizontal"},
    "Tileable Ground Textures": {"PNG": "Grass001_Color Grass001_Normal Ground_Sand Ground_Snow Ground_Mud Rock_Mossy_Color Rock_Mossy_Normal "
                                 "Bricks_Old_Color Planks_Oak_Color Metal_Rusty_Color Cobblestone_Color Lava_Color"},
    "Impact Sounds": {"Audio": "footstep_grass_000 footstep_grass_001 footstep_snow_000 footstep_snow_001 footstep_wood_000 footstep_concrete_000 "
                      "impact_glass_000 impact_glass_heavy_000 impact_metal_000 impact_metal_heavy_000 impact_wood_000 impact_punch_000"},
    "Interface Sounds": {"Audio": "click_001 click_002 click_soft confirm_001 error_001 back_001 open_001 close_001 toggle_001 scroll_001 bong_001"},
    "Weapons And Explosions": {"Audio": "pistol_shot_01 rifle_shot_01 shotgun_reload laser_small_01 laser_large_01 explosion_far explosion_near sword_swing sword_hit"},
    "Quiet Places": {"Music": "Forest_Birds_Loop Rain_On_Leaves_Loop Cave_Drips_Loop Night_Crickets_Loop Village_Morning Calm_Harp"},
    "Boss Battles": {"Music": "Battle_Of_The_Bridge Final_Boss_Theme Drums_Of_War Victory_Fanfare Defeat"},
}
ASKED = {
    "spaceship": {"fighter red", "fighter blue", "bomber heavy", "frigate"},
    "mouse click": {"click", "click soft"},
    "monster that flies": {"bat fly", "dragon small", "ghost"},
    "pine trees": {"tree pine"},
    "treasure chest": {"chest closed", "chest open", "chest wood", "chest wood open", "chest iron"},
    "car": {"car red", "car police"},
    "walking on grass": {"footstep grass"},
    "wood texture": {"planks oak color"},
    "epic boss music": {"final boss theme"},
    "scifi door": {"door sliding", "door airlock"},
}
NONE = ["submarine periscope", "train station"]
FOUND = 10


def plain(name):
    return re.sub(r" \d+$", "", name.lower())


def build(root):
    seed = 0
    for pack, folders in PACKS.items():
        for folder, names in folders.items():
            (root/pack/folder).mkdir(parents=True)
            for name in names.split():
                seed += 1
                at = root/pack/folder/name
                if folder == "OBJ":
                    at.with_suffix(".obj").write_text(MESH.format(-seed))
                elif folder == "PNG":
                    at.with_suffix(".png").write_bytes(png(seed))
                else:
                    sound(at.with_suffix(".wav"), seed, 40 if folder == "Music" else .2)


def sound(path, seed, seconds):
    with wave.open(str(path), "wb") as wav:
        wav.setparams((1, 1, 1000 if seconds > 1 else 8000, 0, "NONE", ""))
        wav.writeframes(bytes((i*seed) % 251 for i in range(int(wav.getframerate()*seconds))))


def main(binary):
    with tempfile.TemporaryDirectory() as tmp:
        root, home = Path(tmp)/"library", Path(tmp)/"home"
        root.mkdir()
        home.mkdir()
        build(root)
        cli(binary, home, "add", root)
        cli(binary, home, "scan", "-j4", "--no-thumbs")
        every = {plain(i["name"]) for i in cli(binary, home, "search", "--limit=500")["items"]}
        hits = 0
        for words, right in ASKED.items():
            start = time.perf_counter()
            answer = cli(binary, home, "search", words, "--limit=20")
            took = (time.perf_counter()-start)*1000
            names = [i["name"] for i in answer["items"]]
            unknown = right-every
            assert not unknown, (unknown, sorted(every))
            place = next((n+1 for n, name in enumerate(names) if plain(name) in right), 0)
            hits += 0 < place <= 5
            print(f"{'yes' if 0 < place <= 5 else 'NO '} {place:>2} of {answer['total']:>3}  {took:.0f} ms  {words}: {', '.join(names[:5])}")
        for words in NONE:
            answer = cli(binary, home, "search", words, "--limit=20")
            assert ("note" in answer) == bool(answer["items"]), words
            print(f"none: {answer['total']}  {words}: {', '.join(i['name'] for i in answer['items'][:5])}  {answer.get('note', '')}")
        print(f"{hits} of {len(ASKED)} have a right one in the first five")
        assert hits >= FOUND
        first = cli(binary, home, "search", "car", "--limit=2")["items"]
        assert {plain(i["name"]) for i in first} == ASKED["car"], "a cart came before a car"
        # another word for it stays behind the word itself, and says so
        wood = cli(binary, home, "search", "wood", "--limit=50")["items"]
        others = [i.get("matched") for i in wood]
        assert others[0] is None and {o for o in others if o} == {"oak", "pine"}
        assert others == sorted(others, key=bool)


if __name__ == "__main__":
    main(Path(sys.argv[1]).resolve())
