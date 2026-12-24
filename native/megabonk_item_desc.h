// Generated from megabonkinfo.org item table (v1.0.69) + game EItem enum / ItemBase class names.
// Index = EItem enum value (0..87). "better descriptions" tooltip text source.
#pragma once

struct MbItemInfo {
    const char* cls;      // ItemBase implementation class simple name (for pause-menu mapping)
    const char* name;
    const char* rarity;
    const char* desc;     // in-game description
    const char* scaling;  // accurate scaling / mechanics from megabonkinfo.org
};

static const MbItemInfo kMbItems[88] = {
    { "ItemKey", "Key", "Common", "+10% chance to open chests for free.", "Hyperbolic scaling" }, // 0 Key
    { "ItemBeer", "Beer", "Rare", "+20% Damage at the cost of -5% Max HP.", "Linear scaling (additive) for damage (+20% per copy)\nLinear scaling (additive) for Max HP (-5% per copy)" }, // 1 Beer
    { "ItemSpikyShield", "Spiky Shield", "Epic", "Gain +2 Thorns for every 1% Armor . Also gains 10% Armor.", "Linear scaling (additive) for thorns (+2 per 1% armor per copy) and armor (+10% raw per copy)\nNote: Armor uses hyperbolic scaling" }, // 2 SpikyShield
    { "ItemBonker", "Big Bonk", "Legendary", "2% chance to BONK an enemy, dealing 20x damage.", "Linear scaling for proc chance, BONK damage multiplier, and explosion radius\nFixed explosion damage (equal to hit damage)\nFixed 1.25x explosion knockback" }, // 3 Bonker
    { "ItemSlipperyRing", "Slippery Ring", "Common", "Increase Evasion by +15%.", "Linear addition per copy (+15% raw value each)\nNOTE: The evasion stat itself uses hyperbolic scaling, so actual evade chance scales non-linearly despite the linear addition." }, // 4 SlipperyRing
    { "ItemCowardsCloak", "Coward's cloak", "Rare", "Boost Movement Speed upon taking damage. Also gains +5% Movement Speed.", "Linear scaling (additive) for permanent movement speed (+5% per copy), max temporary stacks (+2 per copy), and duration (+0.5s per copy)\nFixed +30% movement speed per temporary stack" }, // 5 CowardsCloak
    { "ItemGymSauce", "Gym Sauce", "Common", "Increase Damage by +10%.", "Linear scaling (additive)" }, // 6 GymSauce
    { "ItemBattery", "Battery", "Common", "Increase Attack Speed by +8%.", "Linear scaling (additive)\nNote: Attack Speed from the Battery is in its own bracket (together with Bandits passive)" }, // 7 Battery
    { "ItemPhantomShroud", "Phantom Shroud", "Rare", "After evading, deal 2x Damage next attack, and temporarily increase Attack Speed and Movement Speed.", "Linear scaling (additive) for max evades (+4 per copy)\nLinear scaling (additive) max damage multiplier (+2x per copy)\nLinear scaling for the duration window (+0.5s per copy, capped at 6s at 8 copies)" }, // 8 PhantomShroud
    { "ItemForbiddenJuice", "Forbidden Juice", "Common", "Increase Crit Chance by +10%.", "Linear scaling (additive)" }, // 9 ForbiddenJuice
    { "ItemDemonBlade", "Demonic Blade", "Rare", "Crits have a +25% chance to heal you.", "Linear scaling (additive) for heal factor (+0.25 per copy)\nFixed +1% crit chance (first copy only)" }, // 10 DemonBlade
    { "ItemGrandmasSecretTonic", "Grandma's Secret Tonic", "Epic", "Crits have a 50%chance to explode and damage nearby enemies for 50% damage.", "Linear scaling for explosion radius (but capped at 5 copies or 2.0x size *calculated on pickup)\nFixed 50% proc chance\nFixed 50% explosion damage multiplier" }, // 11 GrandmasSecretTonic
    { "ItemGiantFork", "Giant Fork", "Legendary", "You can eat so much spaghetti with this bad boi. Also crits have a 14% chance to become Megacrits. Gain +15% Crit Chance and increase Megacrit damage by 15% per stack.", "Linear scaling (additive) for crit chance (+15% per copy) and megacrit conversion chance (+14% per copy)\nMegacrit damage multiplier: starts at 4x and increases by +0.15x per extra copy" }, // 12 GiantFork
    { "ItemMoldyCheese", "Moldy Cheese", "Common", "+40% chance to poison enemies on hit. Moldy Cheese my beloved <3.", "Linear scaling (additive)" }, // 13 MoldyCheese
    { "ItemGoldenSneakers", "Golden Sneakers", "Rare", "Earn money by moving around.", "Linear scaling (additive) for gold per meter" }, // 14 GoldenSneakers
    { "ItemSpicyMeatball", "Spicy Meatball", "Legendary", "Attacks have a 25% chance to explode, dealing 65% Damage to surrounding enemies.", "Fixed 25% proc chance (does not scale)\nFixed 65% explosion damage multiplier (does not scale)\nLinear scaling for explosion radius (capped at 8.0 units - reached at 5x meatballs or 2.0x size)" }, // 15 SpicyMeatball
    { "ItemChonkplate", "Chonkplate", "Legendary", "Healing above Max HP allows you to Overheal by 75%. Also gives 20% Lifesteal.", "Linear scaling for overheal (+75% per copy)\nLinear scaling for lifesteal (+20% per copy)" }, // 16 Chonkplate
    { "ItemLightningOrb", "Lightning Orb", "Legendary", "25% chance to summon lightning when hitting enemies. Lightning can now stun enemies.", "Hyperbolic scaling for proc chance and stun chance (capped at 90%)\nLinear scaling for lightning damage multiplier\nFixed 3.0s stun duration (can not be increased from multiple copies)" }, // 17 LightningOrb
    { "ItemIceCube", "Ice Cube", "Legendary", "20% chance to inflict ice damage when hitting enemies. Ice can now freeze enemies.", "Hyperbolic scaling for ice damage proc chance and freeze chance\nLinear scaling for ice damage multiplier\nFixed 3.0s freeze duration" }, // 18 IceCube
    { "ItemDemonicBlood", "Demonic Blood", "Rare", "Increase Max HP by +0,5 per kill (Max 200 stacks).", "Linear scaling (additive) for max stacks (+200 per copy) and max HP bonus (+100 per copy)" }, // 19 DemonicBlood
    { "ItemDemonicSoul", "Demonic Soul", "Epic", "Increase Damage by 0,1% per kill (max 100%).", "Linear scaling (additive) for stack gain and maximum damage" }, // 20 DemonicSoul
    { "ItemBeefyRing", "Beefy Ring", "Epic", "Increase damage by +0.2% per Max HP.", "Linear scaling (additive) for Max HP (+10 per copy) and damage bonus (+0.2% per Max HP per copy)" }, // 21 BeefyRing
    { "ItemDragonfire", "Dragonfire", "Legendary", "15% chance to summon dragonfire when hitting enemies. Fire damage can now apply burn.", "Hyperbolic scaling for proc chance and burn chance" }, // 22 Dragonfire
    { "ItemGoldenGlove", "Golden Glove", "Common", "Earn +15% more Gold from killing enemies.", "Linear scaling (additive)" }, // 23 GoldenGlove
    { "ItemGoldenShield", "Golden Shield", "Rare", "Get extra gold when taking damage.", "Linear scaling (additive) for gold per damage taken\nNote: Gold value recalculates on pickup based on level\nSelf-damage sources (Kevin/Leeching Crystal): reduced gold and an extra cooldown" }, // 24 GoldenShield
    { "ItemZaWarudo", "Za Warudo", "Legendary", "Upon taking damage that would kill you, freeze time. Breaks after one use.", "Linear scaling for number of uses\nStops time for 15s when used (fixed)" }, // 25 ZaWarudo
    { "ItemOverpoweredLamp", "Overpowered Lamp", "Legendary", "+1 chance to proc on hit effects.", "Linear scaling (additive) for proc chances (+1 dice roll per copy)" }, // 26 OverpoweredLamp
    { "ItemFlappyFeathers", "Feathers", "Rare", "Jump higher and further. Also gain +1 Extra Jumps", "Linear scaling (additive) for jump height (+0.15 per copy)\nLinear scaling for jump speed boost (+2.2 per copy)\nLinear scaling for extra jumps (+1 for each copy)" }, // 27 Feathers
    { "ItemGhost", "Ghost", "Common", "Using an interactable summons ghosts.", "Linear scaling (additive) for number of ghosts spawned (+6 per copy)\nFixed damage per ghost" }, // 28 Ghost
    { "ItemSluttyCannon", "Slutty Cannon", "Epic", "20% chance to spawn missiles upon killing an enemy.", "Hyperbolic scaling for proc chance (capped at 60%)\nLinear scaling for damage multiplier" }, // 29 SluttyCannon
    { "ItemTurboSocks", "Turbo Socks", "Common", "Increase Movement Speed by +15%.", "Linear scaling (additive)" }, // 30 TurboSocks
    { "ItemShatteredWisdom", "Shattered Knowledge", "Epic", "XP shards now slice through enemies, dealing damage as they pass. Knowledge really hurts.", "Linear scaling (additive) for shard damage\nNote: Damage calculated on pickup, not on level up" }, // 31 ShatteredWisdom
    { "ItemEchoShard", "Echo Shard", "Rare", "+12% chance to spawn an extra XP shard when killing an enemy.", "Linear scaling (additive) for spawn chance (+12% per copy)" }, // 32 EchoShard
    { "ItemSuckyHoof", "Sucky Magnet", "Legendary", "Periodically drag in all XP around you.", "Decreasing scaling for pull interval (15.0s / copies)\nLinear scaling for pull range (+50.0 units per copy)" }, // 33 SuckyMagnet
    { "ItemBackpack", "Backpack", "Rare", "+1 Projectile Count for all Weapons.", "Linear scaling (additive) for projectile count (+1 per copy)" }, // 34 Backpack
    { "ItemClover", "Clover", "Common", "Increase Luck by +10%.", "Linear scaling (additive)" }, // 35 Clover
    { "ItemCampfire", "Campfire", "Rare", "Standing still heals you.", "Linear scaling (additive) for HP Regen (+1100 per copy while active)" }, // 36 Campfire
    { "ItemRollerblades", "Turbo Skates", "Epic", "The faster you move, the more Attack Speed you gain. The maximum bonus scales very strongly with stacks.", "Quadratic scaling in stacks (maximum attack speed bonus = 0.4 x stacks?)." }, // 37 Rollerblades
    { "ItemSkuleg", "Skuleg", "Common", "Increase Difficulty by +7%.", "Linear scaling (additive)" }, // 38 Skuleg
    { "ItemEagleClaw", "Eagle Claw", "Epic", "66% Damage vs airborne enemies, 8% chance to launch them into the air.", "Linear scaling for damage bonus\nHyperbolic scaling for launch chance\nFixed launch force" }, // 39 EagleClaw
    { "ItemScarf", "Scarf", "Epic", "Deal 50% more Damage while airborne.", "Linear scaling (additive)" }, // 40 Scarf
    { "ItemAnvil", "Anvil", "Legendary", "Weapon Upgrades can now have +1 stats.", "Linear scaling (additive) for weapon upgrade stat bonus (+1 per copy)" }, // 41 Anvil
    { "ItemOats", "Oats", "Common", "Increase Max HP by +25.", "Linear scaling (additive)" }, // 42 Oats
    { "ItemCursedDoll", "Cursed Doll", "Common", "Curse an enemy, dealing 30% of their Max HP every second.", "Linear scaling (additive) for max cursed enemies (+2 per copy)" }, // 43 CursedDoll
    { "ItemEnergyCore", "Energy Core", "Legendary", "Shoot energy orbs at enemies.", "Linear scaling for orbs per burst (+2 orbs per copy)\nFaster firing with more copies" }, // 44 EnergyCore
    { "ItemElectricPlug", "Electric plug", "Rare", "Upon taking damage, send out an electric shock to nearby enemies.", "Linear scaling (additive) for amount of enemies it can target (+4 per copy)" }, // 45 ElectricPlug
    { "ItemBobDead", "Bob (Dead)", "Epic", "For every 14 units moved, summon Bob (he's dead).", "Linear scaling for number of Bobs spawned\nFixed damage per Bob" }, // 46 BobDead
    { "ItemSoulHarvester", "Soul Harvester", "Legendary", "Killing an enemy summons 2 homing souls.", "Linear scaling for soul damage multiplier\nFixed 2 souls per kill\nFixed 3.5s soul duration" }, // 47 SoulHarvester
    { "ItemMirror", "Mirror", "Epic", "Reflect any incoming damage back to the attacker, and gain a short invulnerability.", "Linear scaling (additive) for reflected damage multiplier (+25% per copy)\nDecreasing linear scaling for cooldown (min 4s)\nFixed 0.5s invulnerability duration" }, // 48 Mirror
    { "ItemJoesDagger", "Joe's Dagger", "Legendary", "1% chance to execute an enemy. Performing Execute increases Damage by 1%.", "Damage gained per proc: linear (+1% Damage per copy)" }, // 49 JoesDagger
    { "ItemWeebHeadset", "Weeb Headset", "", "", "" }, // 50 WeebHeadset
    { "ItemSpeedBoi", "Speed Boi", "Legendary", "Upon taking damage below 50% Max HP, slow down time and deal 2x damage.", "Linear scaling for slowdown duration (+2s per copy, capped at 15s)\nFixed 10s cooldown after the slowdown ends\nFixed damage buff of 2x" }, // 51 SpeedBoi
    { "ItemGasmask", "Gas Mask", "Epic", "Gain Armor and Overheal for every enemy infected with poison.", "Linear scaling for maximum caps\nFixed per-stack bonuses\nFixed 1s update interval" }, // 52 Gasmask
    { "ItemToxicBarrel", "Toxic Barrel", "Epic", "Releases a toxic waste upon taking damage, poisoning all nearby enemies.", "Linear scaling for poison stacks and radius\nFixed 0.25s cooldown" }, // 53 ToxicBarrel
    { "ItemHolyBook", "Holy Book", "Legendary", "100 Max HP, 50 HP Regen. Healing will now radiate damage to nearby enemies.", "Linear scaling for Max HP (+100 per copy), HP Regen (+50 per copy), Overheal (+25% per copy), and damage radius\nFixed 1.5s cooldown\nFixed 0.5x damage multiplier per point of healing" }, // 54 HolyBook
    { "ItemBrassKnuckles", "Brass Knuckles", "Rare", "Deal +25% more damage to nearby enemies.", "Linear scaling (additive) for damage bonus (+25% per copy) and radius (+2 units per copy)" }, // 55 BrassKnuckles
    { "ItemIdleJuice", "Idle Juice", "Rare", "The longer you stand still, the more damage you do. Max +100% damage.", "Linear scaling (additive) for max damage bonus (+100% per copy) and time to reach max (+25s per copy)" }, // 56 IdleJuice
    { "ItemKevin", "Kevin", "Epic", "Kevin hates you. +25% chance that Kevin will punch you whenever you hit an enemy. Kevin cannot kill you, but he really wants to.", "Linear scaling (additive) for expected self-damage per hit (+0.25 per copy)" }, // 57 Kevin
    { "ItemBorgor", "Borgar", "Common", "+2% chance to spawn Borgar upon killing an enemy.", "Spawn chance: Linear scaling.\nHeal scaling: Flat-and-Percent Hybrid Scaling (max of the two)" }, // 58 Borgar
    { "ItemMedkit", "Medkit", "Common", "Increase HP Regen by +45.", "Linear scaling (additive)" }, // 59 Medkit
    { "ItemGamerGoggles", "Gamer Goggles", "Epic", "Increased Damage the lower your HP.", "Linear scaling (additive) for damage bonus based on HP percentage\nFixed 1s update interval" }, // 60 GamerGoggles
    { "ItemUnstableTransfusion", "Unstable Transfusion", "Rare", "+35% chance to apply a stack of Bloodmark when hitting an enemy.", "Linear scaling (additive) for Bloodmark application chance (+35% per copy)\nFixed 5s Bloodmark duration" }, // 61 UnstableTransfusion
    { "ItemBloodyCleaver", "Bloody Cleaver", "Legendary", "Lifesteal now activates Bloodmark stacks. Also adds 50% chance to apply Bloodmark.", "Linear scaling for Bloodmark chance on hit (+50% per copy)\nLinear scaling for Bloodmark stacks from lifesteal (lifestealAmount x copies)" }, // 62 BloodyCleaver
    { "ItemCreditCardRed", "Credit Card (Red)", "Rare", "Increase Damage by +2,5% when opening a chest.", "Linear scaling (additive)" }, // 63 CreditCardRed
    { "ItemCreditCardGreen", "Credit Card (Green)", "Epic", "Increase Luck by +2% when opening a chest. Also increase Chest price by +10%", "Linear scaling (additive)" }, // 64 CreditCardGreen
    { "ItemBossBuster", "Boss Buster", "Common", "+15% more damage to Elites and Bosses.", "Linear scaling (additive)" }, // 65 BossBuster
    { "ItemLeechingCrystal", "Leeching Crystal", "Rare", "+50 Max HP at the cost of -50%HP Regen.", "Linear scaling (additive) for Max HP (+50 per copy)\nLinear scaling (multiplicative) for HP Regen (0.5x per copy)" }, // 66 LeechingCrystal
    { "ItemTacticalGlasses", "Tactical Glasses", "Common", "+20% more damage to enemies above 90% HP.", "Linear scaling (additive)" }, // 67 TacticalGlasses
    { "ItemCactus", "Cactus", "Common", "Shoots out spikes upon taking damage. Damage scales with Thorns.", "Linear scaling (additive) for spike damage (+5 per copy)\nLinear scaling for number of spikes (+2 per copy after the first one, capped at 40 spikes)" }, // 68 Cactus
    { "", "Cage Key", "", "", "" }, // 69 CageKey
    { "ItemIceCrystal", "Ice Crystal", "Common", "+7.5% chance to freeze enemies upon hitting them.", "Hyperbolic scaling for proccing\nLinear scaling on the duration of the freeze (but capped at 6s)" }, // 70 IceCrystal
    { "ItemTimeBracelet", "Time Bracelet", "Common", "+8% XP Gain. Definitely not just a normal watch.", "Linear scaling (additive)\nNote: XP from Time bracelet is in its own XP bracket (together with spacemans passive)" }, // 71 TimeBracelet
    { "ItemGlovesLightning", "Thunder Mitts", "Rare", "Upon hitting an enemy, clap their cheeks so hard it generates a lightning strike. 10s cooldown.", "Linear scaling (additive) for lightning strike damage\nFixed 10s cooldown\nFixed 3s stun duration\nFixed 8m radius" }, // 72 GloveLightning
    { "ItemGlovesPoison", "Moldy Gloves", "Rare", "Creates a moldy poison cloud upon hittin an enemy. the gloves are covered in a moist, moldy and slimy texture.", "Linear scaling (additive) for explosion damage\nFixed 9.5s cooldown\nFixed 15 unit radius\nFixed 10 poison stacks" }, // 73 GlovePoison
    { "ItemGlovesBlood", "Slurp Gloves", "Epic", "Cast blood magic upon hitting an enemy, damaging nearby enemies and healing you for 7.5%. 9s cooldown.", "Linear scaling (additive) for explosion damage and bloodmark stacks applied\nFixed 9s cooldown\nFixed radius of 10\nHealing amount does not scale with more copies" }, // 74 GloveBlood
    { "ItemGlovesCursed", "Cursed grabbies", "Epic", "+10% difficulty, 0.8x Max HP. 5% to cast cursed magic upon hitting an enemy, damaging nearby enemies.", "Hyperbolic scaling for proc chance (capped at 50%)\nLinear scaling for explosion damage and difficulty\nMultiplicative scaling for Max HP penalty (0.8x per copy)\nFixed 4.0-unit explosion radius" }, // 75 GloveCurse
    { "ItemGlovesPower", "Power Gloves", "Legendary", "8% chance upon hitting an enemy to create a giant blast, damaging and knocking away enemies.", "Hyperbolic scaling for proc chance\nLinear scaling for blast radius and damage\nDecreasing linear scaling for cooldown (clamped between 0.2s and 1.5s)" }, // 76 GlovePower
    { "ItemWrench", "Wrench", "Common", "Charge Shrine: Charge 4% faster and get 7.5% increased rewards.", "Linear scaling (additive)\nShrine charge time: 5s base, reduced linearly by 4% per copy. Capped at a minimum 0.2s after getting 24 wrenches." }, // 77 Wrench
    { "ItemBeacon", "Beacon", "Rare", "Charging a Charge Shrine will turn it into a healing zone. Also spawn +2 extra Charge Shrine for future stages.", "Linear scaling (additive)" }, // 78 Beacon
    { "", "Golden Ring", "Legendary", "It doesn't seem to do anything...", "None" }, // 79 GoldenRing
    { "ItemQuinsMask", "Quin's Mask", "Epic", "Thorns damage has a 50% chance to explode.", "Linear scaling for thorns bonus and explosion radius (capped at 10.0)\nFixed 50% proc chance\nFixed 50% explosion damage multiplier" }, // 80 QuinsMask
    { "", "Crypt Key", "", "", "" }, // 81 CryptKey
    { "ItemOldMask", "Old Mask", "Common", "Increase elite spawn increase by +15%", "Linear scaling (additive) for elite spawn chance (+15% per copy)\nNote: Old mask is in its own bracket & gets multiplied with elite spawn chance from other sources" }, // 82 OldMask
    { "ItemSnek", "Snek", "Legendary", "Apply +4 stacks of poison and get a 5% chance to instantly burst all the poison damage when hitting an enemy.", "Linear scaling (additive) for poison stacks applied (+4 per copy) and burst chance (+5% per copy)\nLinear scaling for instant burst damage multiplier (0.4x per copy + 0.5 base)" }, // 83 Snek
    { "ItemPotSteel", "Pot (Stainless Steel)", "Legendary", "More room to cook. +10 max level for all weapons. Gives one less max level per stack, for a minimum of 2 at 9 stacks.", "Decreasing linear scaling (diminishing returns) per additional copy, with a minimum of +2 max weapon levels per copy (from 9+ stacks)" }, // 84 Pot
    { "ItemBobLantern", "Bob's Light", "Epic", "A sphere of light explodes every 45s, killing all nearby enemies. Stacks reduce cooldown by 3s and increases radius by 10m.", "Cooldown: decreasing linear scaling with a minimum of 5s (-3s per stack)\nRadius: linear scaling with a maximum of 250 (+10 per stack)" }, // 85 BobsLantern
    { "ItemPumpkin", "Pumpkin", "Rare", "Spawn +8 extra pots for future stages, and increase their reward by 18%", "Linear scaling (additive)" }, // 86 Pumpkin
    { "ItemWizardsHat", "Wizard's Hat", "Legendary", "Expand magical knowlegde. +10 max levels for all tomes. Gives one less max level per stack, for a minimum of 2 at 9 stacks", "Decreasing linear scaling (diminishing returns) per additional copy, with a minimum of +2 max tome levels per copy (from 9+ stacks)" }, // 87 WizardsHat
};
static const int kMbItemCount = 88;
