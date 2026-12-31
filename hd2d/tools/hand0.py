# Light world: (x, y, level) for the open ground around a cell; slopes as outlines. All in world cells (512x512).
LEVEL=[
 # Kakariko, race and library: village -3, a terrace, two yards and the road, each one step lower
 (105,338,-3.7),(98,339,-3.7),(88,350,-3.7),(110,362,-4.4),(60,356,-4.4),(20,350,-4.4),(24,342,-4.4),(6,361,-4.4),
 (96,365,-4.4),(105,370,-5.2),(60,378,-5.2),(20,372,-5.2),(90,374,-5.2),
 # shore of Lake Hylia: between the grass and the water
 
 # rocks east of the desert
 (370,440,-4.5),(465,415,-3),(465,84,1),(104,412,-3),(124,450,-4),
 # Eastern Palace, from the temple down to the gate
 (500,212,2),(470,215,1),(390,215,0),(400,215,-1),(430,245,-1),(416,232,-2),(490,247,-1),
 (412,262,-1),(450,262,-1),(470,262,-2),(435,290,-2),(504,272,-2),(504,290,-2),(485,285,-3),(400,305,-3),
 # rim between the witch and the Eastern Palace
 
 # far west and south-west rim
 (1,448,-3),(2,390,-2),
 # castle yards
 (232,232,-3),(212,250,-3),
 # river below the bridge, its south bank
 (354,236,-3),(342,251,-2),
 # Eastern Palace: the temple stands on a few low steps
 # clouds in the east
 
 # Death Mountain: west island, bridge and tower stand on the plateau; the chasm
 
]
SLOPE=[
 # desert: west of the palace, north between the cactuses, east edge
 [(22,450),(37,447),(41,460),(48,466),(50,512),(36,512),(28,492)],
 [(69,417),(84,422),(95,428),(95,439),(72,430),(60,429)],
 [(95,428),(107,432),(104,512),(91,512),(91,437)],
 # Kakariko: both ends of the upper cliff
 [(32,208),(38,208),(43,218),(43,226),(32,224)],[(98,212),(118,212),(118,224),(98,224)],
 # woods north of the race, east of the yards
 [(12,319),(64,319),(66,342),(50,342),(50,334),(12,334)],
 [(118,334),(134,334),(134,341),(118,341)],[(118,346),(134,346),(134,362),(118,362)],[(116,356),(136,356),(136,384),(114,384),(114,364)],
 [(88,353),(100,353),(100,365),(88,365)],[(84,366),(98,366),(98,378),(84,378)],[(108,328),(118,328),(118,336),(108,336)],[(84,342),(96,342),(96,346),(84,346)],
 # river bank towards the stone field
 [(326,250),(358,250),(362,262),(354,263),(326,263)],
 # Death Mountain: upper bridge, broken ladder, long plateau
 [(298,63),(303,63),(303,88),(298,88)],[(345,53),(365,53),(365,64),(345,64)],
 # Lake Hylia: down to the pocket in the west, up to the plateau in the east
 [(340,434),(347,434),(347,445),(337,445)],[(486,464),(504,464),(504,484),(492,484),(492,470)],
 # gorge west of the lake: both ends of its paths; meadow of the statues down to the sand
 [(319,475),(326,475),(324,484),(319,486)],[(271,477),(281,477),(284,486),(270,491),(268,486)],
 [(315,390),(328,390),(328,401),(315,401)],[(313,441),(321,441),(321,453),(313,453)],
 # woods: to the lumberjack below the trees; fortune teller: ends of the cliffs
 [(112,14),(142,14),(142,25),(112,25)],
 [(56,128),(112,128),(120,136),(120,147),(110,147),(106,140),(64,140),(64,156),(56,156)],[(114,132),(146,132),(146,150),(137,150),(137,140),(120,140),(116,147)],
 # lumberjack's southern neighbour: way up between two cliffs
 [(176,142),(185,142),(185,156),(176,156)],
 # Death Mountain: passage by the caves; Eastern Palace: rim and way out
 [(402,76),(409,76),(409,83),(402,83)],[(493,314),(500,314),(502,328),(493,328)],
]
# (level, x0, y0, x1, y1): all open ground in the rectangle
FLAT=[
 (-2,0,0,128,128),
 (-3,216,192,297,284),                                      # castle
 (-3,150,141,154,145),(-3,340,153,344,157),(-3,360,165,364,169),(-3,334,239,338,243),(-3,468,409,472,413),   # jetties lie on the water
 (-4.5,362,405,366,410),(-4.5,428,413,432,417),(-4.5,406,451,410,455),(-4.5,480,471,484,475),
 (2,470,188,512,192),(7,344,23,374,29),
]
# (level, x, y, x0, y0, x1, y1): the open ground around cell x,y inside the rectangle
FILL=[
 # fortune teller north of Kakariko
 (-1,90,144,64,140,112,152),(-1,126,144,118,140,137,150),
 (-1,195,155,185,143,215,170),
 # Eastern Palace
 (2,482,212,476,190,508,220),(2.3,491,203,487,192,495,206),(1,472,224,452,192,508,230),(0,472,238,436,218,488,247),(0,500,238,494,232,508,248),
 (-1,448,205,440,192,457,232),(0,462,202,456,196,468,206),(0,390,220,386,194,446,253),(-2,468,262,452,252,490,282),
 (-3,452,308,392,266,512,316),(-2,430,317,403,312,492,326),(-2,506,318,500,312,512,356),
 # rim between the witch and the Eastern Palace
 (.5,400,190,384,150,478,192),(1.4,426,190,418,184,434,192),
 # Death Mountain: clouds, the long lawn along the top, the field with the warp
 (6,196,1,192,0,512,64),(6,440,1,192,0,512,64),(6,350,45,332,29,380,54),(6,350,10,192,0,512,64),(6,210,32,192,0,512,64),(6,450,56,448,38,512,64),
 (7,210,15,196,0,234,20),(7,285,26,248,0,304,40),(7,310,14,303,0,345,40),(7,336,30,320,14,345,40),(7,390,28,370,14,448,40),(7,460,20,424,4,512,58),
 (7,210,42,199,36,264,64),(8,228,34,222,27,243,46),(6,252,3,236,0,266,10),(6,285,50,274,33,318,64),
 (7,245,12,228,10,268,15),(7,355,26,340,24,376,29),
 (0,320,100,284,84,346,112),(-1,200,112,194,96,262,126),(1,416,72,407,68,424,89),(1,396,84,390,66,408,88),(2,206,80,196,70,264,110),(-1,397,117,386,106,410,122),
 # Zora: meadow below the ladder
 (1,486,100,466,64,494,106),(1,474,90,466,64,494,106),
 # south of Kakariko
 (-5.2,75,378,10,364,104,384),(-4.4,5,361,0,356,12,368),
 # gorge west of the lake, sand south of it
 (-2,312,424,306,394,322,450),(-3,318,488,310,472,352,494),(-2,324,420,320,394,350,484),(-1,318,470,308,452,330,486),(-1,300,386,288,370,336,396),
 (-4,300,490,262,462,512,508),(-4,332,448,326,440,348,456),(-3,404,493,399,486,411,500),
 # around Lake Hylia: north bank, island, hills, the ice cave
 (-3,434,400,422,318,440,416),(-3,405,444,390,436,424,452),(-2,402,428,388,424,424,438),(-2,440,465,430,430,456,478),(-1,450,445,446,434,458,460),
 (-2,470,402,448,386,508,472),(-2,502,285,478,262,512,304),
]
# no slope where two drawings of the same place do not match
CUT=[(116,0,140,92),(342,20,376,31),(320,40,384,64),(192,0,222,36),(222,0,268,28),(448,60,512,68),(292,228,299,268),(214,228,219,244),(128,444,200,452)]
# (x0, y0, x1, y1): walls without any ground in them: tower of Death Mountain, mountain east of the Eastern Palace
ROCK=[(273,0,302,23),(506,192,512,312)]

# Top of Death Mountain as the user set it: everything above the long ledge is 8, everything below it 7, no slopes.
# Clouds and the way along the southern wall are 7.
_top=lambda f: f[2]<66 and f[1]>190
_clouds=[(7,)+f[1:] for f in FILL if _top(f) and f[0]==6 and f[1:3]!=(285,50)]
FILL=[f for f in FILL if not _top(f)]+_clouds+[(8,210,15,192,0,234,22),(8,228,34,192,0,345,42),(8,285,26,248,0,345,42),(8,310,14,303,0,345,40),(8,336,30,320,14,345,40),(8,390,28,370,14,448,40),(8,460,20,424,4,512,58),
 (7,210,42,192,36,304,64),(7,285,50,192,33,318,64),(7,335,57,320,54,384,62),(8,245,12,228,10,268,15),(8,355,26,340,24,376,29)]
FLAT=[f for f in FLAT if f!=(7,344,23,374,29)]+[(8,344,23,374,29)]
SLOPE=[p for p in SLOPE if p!=[(345,53),(365,53),(365,64),(345,64)]]
CUT=[c for c in CUT if c!=(320,40,384,64)]+[(192,0,304,64),(320,29,366,64)]
FILL+=[(7,335,45,330,38,380,54),(0,380,92,366,80,400,104)]
# Chasm of Death Mountain: its islands are as high as their fronts are drawn, and it has one bottom.
FILL+=[(0,355,79,350,74,362,84),(0,360,115,355,111,374,120),(-1.5,360,107,320,92,384,128)]
# the tips of the upper meadow on both sides of the mountain with the two peaks
FILL+=[(8,231,42,231,42,232,43),(8,268,42,268,42,269,43)]

# Pocket of sand west of the pond at the ice cave: one wall above the lawn.
LEVEL+=[(452,412,-1)]

# South of the river by the witch: the way, the yard with the rock piles and the witch's lawn are one lawn. The pit in
# the yard and the sand above it are one step below and above it; the climb is further north, towards Zora.
LEVEL+=[(475,150,-2),(478,182,-3),(490,140,-1)]

# The lawn on the rim around the witch's yard is one surface, all the way round to its tip in the north-east.
# The rock beyond it in the east stands higher.
FILL+=[(.5,509,150,380,100,512,192),(2,511,164,506,158,512,176),(2,511,187,500,182,512,192)]
# It ends where the map of the Eastern Palace begins, nothing climbs from one to the other.
CUT+=[(448,184,512,200)]
FILL+=[(-1,457,194,456,192,459,198),(0,461,193,460,192,462,196),(6,511,70,506,64,512,81)]

# The sand of the desert is one plain, nothing climbs in it. The rock in its south-east is two walls high, the ground
# north of that one wall lower, and so is the way along the southern edge.
SLOPE=[p for p in SLOPE if p[0] not in ((22,450),(69,417),(95,428))]
FILL+=[(-5,78,480,0,414,128,508),(-1,118,480,106,466,139,488),(-4,60,506,36,500,128,512),(-4,120,508,104,504,128,512),(-3,60,511,56,510,65,512),(-3,118,511,113,510,123,512)]
# West of the cave in the gorge the ground is one wall above the yard of the cave.
FILL+=[(-2,130,456,128,448,142,468)]
# Sand south of the haunted grove, with the cave: one wall above the lawn. The ground over the cave and south of the sand
# is one wall higher still; from the desert's edge in the west the way climbs up to it.
SLOPE=[p for p in SLOPE if not all(110<x<136 and 420<y<445 for x,y in p)]+[[(107,404),(114,394),(128,394),(128,403),(124,406),(124,436),(118,428),(107,416)]]
FILL+=[(-2,145,430,129,416,164,441),(-1,132,412,124,403,142,436)]
# The ledge around the desert palace: the sand inside of it climbs from the wall of the palace to the ledge, which is one
# wall high, and comes down to the plain at both of its ends. The wall itself stands level.
FILL+=[(-4,52,436,52,424,60,452),(-4,48,453,46,452,56,458)]
SLOPE+=[[(36,448),(52,448),(52,452),(46,452),(46,459),(42,459),(36,451)],[(50,424),(52,424),(52,448),(50,448)],[(50,416),(71,416),(71,420),(64,424),(50,424)]]
SET=[(-5,48,422,50,447),(-5,40,444,50,447)]  # also walls and the like

# South bank of the moat east of the castle: flat above the water, only the grass way to its east and south climbs.
SET+=[(-2,326,249,350,255)]
