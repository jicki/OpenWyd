# -*- coding: utf-8 -*-
"""Complete Simplified Chinese translator for all 3,304 active items & skills
in v769ClientRelease/Itemname.bin (+ UI/Itemname.bin) and Servidor/Data/TMSrv/ItemList.csv.

ReadItemName() contract:
  - 68 bytes per record: <int32 Index> + <64-byte Name>
  - On disk: Name[j] = (plain[j] + j) & 0xFF for j in 0..61; Name[62..63] = 0
  - Plain name must be <= 61 UTF-8 bytes (so strlen(Name) < 62).
"""

from __future__ import annotations

import re

# ---------------------------------------------------------------------------
# 1. Exact ID overrides: classes, all skills (base + Sephira + Warrior),
#    Warrior equipment, Transcendence skill books, and iconic items.
# ---------------------------------------------------------------------------
EXACT_ITEM_ID_ZH: dict[int, str] = {
    # Classes / Faces
    1: "圣骑士", 6: "圣骑士", 7: "圣骑士", 8: "圣骑士", 9: "圣骑士",
    11: "魔法师", 16: "魔法师", 17: "魔法师", 18: "魔法师", 19: "魔法师",
    21: "驯兽师", 22: "狼人", 23: "熊人", 24: "阿斯塔罗斯", 25: "泰坦",
    26: "驯兽师", 27: "驯兽师", 28: "驯兽师", 29: "驯兽师",
    31: "女猎手", 32: "伊甸", 36: "女猎手", 37: "女猎手", 38: "女猎手", 39: "女猎手",
    45: "战士",

    # Classic consumables & refine materials
    400: "小型生命药水", 401: "中型生命药水", 402: "大型生命药水",
    403: "特级生命药水", 404: "超级生命药水",
    405: "小型法力药水", 406: "中型法力药水", 407: "大型法力药水",
    408: "特级法力药水", 409: "超级法力药水",
    410: "回城卷轴", 411: "回城卷轴(绑定)",
    412: "奥利哈刚粉末", 413: "拉克托粉末",
    414: "解毒剂", 415: "生命祝福药水", 416: "法力祝福药水",
    417: "小块蓝宝石", 418: "蓝宝石", 419: "奥利哈刚碎片", 420: "拉克托碎片",

    # TransKnight skills (5000..5023)
    5000: "狂怒旋风", 5001: "神圣之触", 5002: "双重斩击", 5003: "仁慈守护",
    5004: "狂热信仰", 5005: "生命光环", 5006: "神圣狂怒", 5007: "命运裁决",
    5008: "冲锋突击", 5009: "武器大师", 5010: "致命打击", 5011: "雷霆强袭",
    5012: "凤凰剑气", 5013: "战魂附身", 5014: "战斗直觉", 5015: "暴击护甲",
    5016: "疾风追击", 5017: "烈焰之剑", 5018: "反击斩", 5019: "寒冰之刃",
    5020: "灵魂冲击", 5021: "剧毒刺击", 5022: "歼灭斩", 5023: "冰霜风暴",

    # Foema skills (5024..5047)
    5024: "魔法箭", 5025: "净化解毒", 5026: "闪光术", 5027: "治疗术",
    5028: "神圣震击", 5029: "群体恢复", 5030: "神圣审判", 5031: "复苏术",
    5032: "火球术", 5033: "闪电箭", 5034: "寒冰长矛", 5035: "陨石风暴",
    5036: "暴风雪", 5037: "雷霆怒击", 5038: "火焰凤凰", 5039: "地狱烈焰",
    5040: "剧毒迷雾", 5041: "疾速祝福", 5042: "空间传送", 5043: "魔法护盾",
    5044: "魔力附魔", 5045: "雅典娜之触", 5046: "法力掌控", 5047: "魔力驱散",

    # BeastMaster skills (5048..5071)
    5048: "烈焰魔兽", 5049: "以太之焰", 5050: "精灵之音", 5051: "虚弱诅咒",
    5052: "大地之怒", 5053: "元素护盾", 5054: "元素之力", 5055: "复仇之灵",
    5056: "召唤神鹰", 5057: "召唤野猪", 5058: "召唤野狼", 5059: "召唤棕熊",
    5060: "召唤猛虎", 5061: "召唤巨猩", 5062: "召唤黑龙", 5063: "召唤魅魔",
    5064: "狼人变身", 5065: "元素护甲", 5066: "熊人变身", 5067: "折磨之盾",
    5068: "阿斯塔罗斯变身", 5069: "高等变形", 5070: "泰坦变身", 5071: "伊甸变身",

    # Huntress skills (5072..5095)
    5072: "致命一击", 5073: "幻影分身", 5074: "狂暴激发", 5075: "冰霜附魔",
    5076: "免疫护佑", 5077: "凝神冥想", 5078: "钢铁长矛", 5079: "雷电风暴",
    5080: "猎豹突袭", 5081: "幽灵链接", 5082: "猎人专精", 5083: "材料萃取",
    5084: "炼金术", 5085: "黄金护盾", 5086: "以太爆破", 5087: "灵魂互换",
    5088: "暗影之刃", 5089: "强化闪避", 5090: "猎手之眼", 5091: "鹰眼术",
    5092: "毒蛇剧毒", 5093: "空刃斩", 5094: "暗影守护", 5095: "隐身术",

    # General / Sephira base skills (5096..5102)
    5096: "超越之力", 5097: "守护炮台", 5098: "荆棘之墙", 5099: "复活术",
    5100: "精神集中", 5101: "幽灵之力", 5102: "灵魂界限",

    # Sephira / 8th+ skills (5400..5447)
    5400: "神圣庇护", 5401: "神圣祝福", 5402: "烈焰发射", 5403: "寒霜强击",
    5404: "血手印", 5405: "武器宗师", 5406: "剑术宗师", 5407: "疾风风暴",
    5408: "魔法镜面", 5409: "冰霜连结", 5410: "冰霜反制", 5411: "封印大师",
    5412: "圣泉涌动", 5413: "绝对守护", 5414: "生命波纹", 5415: "圣光之力",
    5416: "奥秘魔法", 5417: "冰冻精通", 5418: "雷霆之力", 5419: "雷霆升腾",
    5420: "记忆清除", 5421: "致残打击", 5422: "特技宗师", 5423: "异界转换",
    5424: "反魔护盾", 5425: "烈焰抗性", 5426: "抗性削弱", 5427: "燃魔大师",
    5428: "精神统一", 5429: "终极召唤", 5430: "强力召唤", 5431: "寒冰护甲",
    5432: "坚韧甲壳", 5433: "强化荆棘", 5434: "武器强化", 5435: "最后抵抗",
    5436: "极限反击", 5437: "疾攻精通", 5438: "技能宗师", 5439: "绝对冰冻",
    5440: "宗师点数", 5441: "灵魂吸收", 5442: "战利掠夺", 5443: "灵魂强化",
    5444: "直击射击", 5445: "灵巧利爪", 5446: "撕裂流血", 5447: "致命伏击",

    # Warrior (5th Class) 24 Skills (5460..5483)
    5460: "狂野斩击", 5461: "旋风顺劈", 5462: "粉碎重击", 5463: "嗜血战吼",
    5464: "处决猛击", 5465: "巨剑精通", 5466: "震地猛砸", 5467: "灾厄裂斩",
    5468: "盾牌猛击", 5469: "钢铁守卫", 5470: "挑衅怒吼", 5471: "壁垒姿态",
    5472: "反击横扫", 5473: "不屈意志", 5474: "堡垒之墙", 5475: "神盾巨像",
    5476: "冲锋跃击", 5477: "破甲重斩", 5478: "战争呐喊", 5479: "裂空冲击波",
    5480: "战斗狂热", 5481: "风暴冲锋", 5482: "女武神战旗", 5483: "征服者之怒",

    # Sephira skill books (5500..5547)
    5500: "神圣庇护技能书", 5501: "神圣祝福技能书", 5502: "烈焰发射技能书",
    5503: "寒霜强击技能书", 5504: "血手印技能书", 5505: "武器宗师技能书",
    5506: "剑术宗师技能书", 5507: "疾风风暴技能书", 5508: "魔法镜面技能书",
    5509: "冰霜连结技能书", 5510: "冰霜反制技能书", 5511: "封印大师技能书",
    5512: "圣泉涌动技能书", 5513: "绝对守护技能书", 5514: "生命波纹技能书",
    5515: "圣光之力技能书", 5516: "奥秘魔法技能书", 5517: "冰冻精通技能书",
    5518: "雷霆之力技能书", 5519: "雷霆升腾技能书", 5520: "记忆清除技能书",
    5521: "致残打击技能书", 5522: "特技宗师技能书", 5523: "异界转换技能书",
    5524: "反魔护盾技能书", 5525: "烈焰抗性技能书", 5526: "抗性削弱技能书",
    5527: "燃魔大师技能书", 5528: "精神统一技能书", 5529: "终极召唤技能书",
    5530: "强力召唤技能书", 5531: "寒冰护甲技能书", 5532: "坚韧甲壳技能书",
    5533: "强化荆棘技能书", 5534: "武器强化技能书", 5535: "最后抵抗技能书",
    5536: "极限反击技能书", 5537: "疾攻精通技能书", 5538: "技能宗师技能书",
    5539: "绝对冰冻技能书", 5540: "宗师点数技能书", 5541: "灵魂吸收技能书",
    5542: "战利掠夺技能书", 5543: "灵魂强化技能书", 5544: "直击射击技能书",
    5545: "灵巧利爪技能书", 5546: "撕裂流血技能书", 5547: "致命伏击技能书",

    # High-level items (5548..5602)
    5548: "凯西亚秘药(24小时)", 5549: "僵尸地下城入场券", 5550: "僵尸地下城宝箱",
    5551: "灵魂碎片", 5552: "传说护符(Lv0)", 5553: "传说护符(Lv1)",
    5554: "传说护符(Lv2)", 5555: "传说护符(Lv3)", 5556: "传说护符(Lv4)",
    5557: "传说护符(Lv5)", 5558: "奥术净化石(小)", 5559: "传说护符(Lv0)",
    5560: "传说护符(Lv1)", 5561: "传说护符(Lv2)", 5562: "传说护符(Lv3)",
    5563: "传说护符(Lv4)", 5564: "传说护符(Lv5)", 5565: "奥术净化石(Lv0)",
    5566: "奥术净化石(Lv1)", 5567: "奥术净化石(Lv2)", 5568: "奥术净化石(Lv3)",
    5569: "奥术净化石(Lv4)", 5570: "奥术净化石(Lv5)", 5571: "奥术萃取石",
    5572: "凯西亚之箭", 5573: "克塞夫秘药", 5600: "高级精灵之尘",
    5602: "流放敕令",

    # Warrior Equipment (6100..6124)
    6100: "战士精铁巨剑", 6101: "先锋战盔", 6102: "先锋战甲",
    6103: "先锋护腿", 6104: "先锋战靴",
    6110: "猩红大剑", 6111: "狂战士战盔", 6112: "狂战士战甲",
    6113: "狂战士护腿", 6114: "狂战士护手",
    6120: "泰坦战刃", 6121: "泰坦护手", 6122: "泰坦战甲",
    6123: "泰坦护腿", 6124: "泰坦战靴",

    # Transcendence Skill Books (6130..6134)
    6130: "圣骑士超越技能书",
    6131: "魔法师超越技能书",
    6132: "驯兽师超越技能书",
    6133: "女猎手超越技能书",
    6134: "战士超越技能书",
}

# ---------------------------------------------------------------------------
# 2. Complete lowercase token -> Simplified Chinese dictionary covering 100%
#    of tokens across all 3,304 active items.
# ---------------------------------------------------------------------------
STOPWORDS: set[str] = {"de", "da", "do", "das", "dos", "em", "of", "para"}

# Equipment / item head nouns (placed at the END in Chinese modifier-noun order)
HEAD_NOUNS: set[str] = {
    "botas", "bota", "boots", "sapatos",
    "calça", "calças", "pants", "saia",
    "elmo", "chapéu", "bandana", "coroa", "helm",
    "armadura", "peitoral", "túnica", "tunica", "robe", "cota", "malha", "jaqueta", "casaco", "roupa", "armor", "traje", "fantasia",
    "luvas", "luva", "manoplas", "manopla", "monaplas", "braçadeira", "bracelete", "gloves",
    "escudo", "broquel", "aegis",
    "espada", "lâmina", "lamina", "sabre", "katana", "florete", "rapier", "cimitarra", "gladio", "adaga", "faca", "stiletto", "claymore", "warblade", "greatsword",
    "arco", "dardo", "flecha", "javelin", "bumerangue", "bumerang", "chakram",
    "lança", "tridente",
    "machado", "foice", "tomahawk",
    "martelo", "maça", "porrete",
    "garra", "garras",
    "cajado", "varinha", "bastão", "cetro", "staff",
    "poção", "potion", "elixir", "remédio", "antídoto", "pílula", "pilula",
    "pergaminho", "pergamino", "escritura", "carta", "bilhete", "cupom", "coupon", "ticket", "convite", "ingresso", "passagem", "envelope", "mandado",
    "pedra", "cristal", "gema", "jóia", "esfera", "orb", "disco", "runa", "runas", "shard",
    "amuleto", "anel", "brinco", "colar", "pingente", "ankh", "medalha", "emblema", "símbolo", "simbolo", "selo", "seal", "capa", "manto",
    "ovo", "cria", "criade", "âmago", "ração", "comida", "sela",
    "baú", "caixa", "box", "bolsa", "kit", "pacote", "conjunto", "pocket",
    "chave", "mapa", "livro", "book", "barra", "moeda", "moedas", "poeira", "pedaço", "resto", "fragmenta",
    "tintura", "removedor", "extrator", "extração", "catalisador", "purificador", "restaurador", "acelerador", "stabilizer",
    "bandagem", "trombeta", "fruto", "semente", "vela", "folha", "dente", "molar", "unha", "cabelo", "coração", "olho", "cabeça", "rosto", "face", "asa", "bola", "galho", "árvore", "feijão", "pão", "salsicha", "carne", "frango", "panqueca", "chocolate", "marmita", "bebida", "bebidas", "doce", "feno", "cenoura", "lágrima", "pista", "muro", "canhão", "torre", "porta", "portão", "cubo", "círculo", "círc", "fúria", "cruz", "presas", "colheita", "arma",
    "cavalo", "montaria", "mont", "mount", "horse", "unicórnio", "unicornio", "pegasus", "pégasus", "fenrir", "grifo", "hipogrifo", "dragão", "urso", "lobo", "tigre", "javali", "porco", "gorila", "pantera", "serpente", "aranha", "escorpião", "morcego", "corvo", "águia", "aguia", "condor", "pomba", "baleia", "rã", "sapo", "coelho", "galinha", "lagarto", "cabra", "esqueleto", "zumbi", "troll", "orc", "golem", "aquagolem", "ciclope", "minotauro", "hidra", "gárgula", "gorgon", "lich", "demônio", "diablo", "balrog", "succubus", "gremlin", "ent", "treant", "mantícora", "behemot", "behemoth", "verme", "imp", "anjo", "angel", "fada", "fadas", "elfo", "elfos", "valquíria", "monge", "guerreiro", "guerreira", "cavaleiro", "cav", "arqueiro", "arq", "mago", "feiticeiro", "feiticeira", "assassino", "assassina", "ferreiro", "comerciante", "artesão", "capitão", "comandante", "chefe", "rei", "rainha", "lorde", "mestre", "aprendiz", "guarda", "guardião", "guardiã", "guardiãs", "soldado", "lutador", "caçador", "caçadora", "herói", "campeão", "campeões", "profeta", "andarilho", "andarílho", "aventureiro", "aventureiros", "dançarina", "anfitriã", "coveiro", "jardineiro", "médico", "batedor", "monstro", "montro",
}

TOKEN_ZH: dict[str, str] = {
    # Core nouns & equipment
    "anct": "远古", "botas": "战靴", "bota": "战靴", "boots": "战靴", "sapatos": "鞋靴",
    "calça": "护腿", "calças": "护腿", "pants": "护腿", "saia": "战裙",
    "elmo": "头盔", "chapéu": "帽子", "bandana": "头巾", "coroa": "王冠", "helm": "战盔",
    "armadura": "铠甲", "peitoral": "胸甲", "túnica": "法袍", "tunica": "法袍", "robe": "长袍",
    "cota": "锁甲", "malha": "链甲", "jaqueta": "皮夹克", "casaco": "外套", "roupa": "服饰",
    "armor": "护甲", "traje": "时装", "fantasia": "装扮",
    "luvas": "手套", "luva": "手套", "manoplas": "护手", "manopla": "护手", "monaplas": "护手",
    "braçadeira": "护腕", "bracelete": "手镯", "gloves": "护手",
    "escudo": "盾牌", "broquel": "圆盾", "aegis": "神盾",
    "espada": "长剑", "lâmina": "战刃", "lamina": "利刃", "sabre": "军刀", "katana": "武士刀",
    "florete": "细剑", "rapier": "刺剑", "cimitarra": "弯刀", "gladio": "短剑",
    "adaga": "匕首", "faca": "短刀", "stiletto": "锥刃", "claymore": "大剑",
    "warblade": "战刃", "greatsword": "巨剑", "tsurugi": "古剑",
    "arco": "长弓", "dardo": "飞镖", "flecha": "箭矢", "javelin": "标枪",
    "bumerangue": "回旋镖", "bumerang": "回旋镖", "chakram": "战轮",
    "lança": "长矛", "tridente": "三叉戟",
    "machado": "战斧", "foice": "镰刀", "tomahawk": "投斧",
    "martelo": "战锤", "maça": "钉头锤", "porrete": "重棒",
    "garra": "利爪", "garras": "利爪",
    "cajado": "法杖", "varinha": "魔杖", "bastão": "权杖", "cetro": "圣杖", "staff": "法杖",
    "arma": "武器", "armas": "武器", "weapon": "武器",

    # Materials & qualities
    "aço": "精钢", "ferro": "精铁", "iron": "精铁", "metal": "精金", "bronze": "青铜",
    "couro": "皮革", "cauro": "皮革", "duro": "硬质", "pano": "布制", "seda": "丝绸",
    "pele": "兽皮", "animal": "野兽", "osso": "白骨", "ossso": "白骨", "concha": "贝壳",
    "madeira": "木质", "wooden": "木制", "ouro": "黄金", "dourado": "黄金", "dourada": "黄金", "douradas": "黄金",
    "prata": "白银", "prateado": "银色", "prateada": "银色", "platinada": "白金",
    "mythril": "秘银", "mytril": "秘银", "mithril": "秘银", "oriharucon": "奥利哈刚",
    "lactolerium": "拉克托", "adamantita": "精金石", "níquel": "镍金",
    "diamante": "钻石", "rubi": "红宝石", "esmeralda": "祖母绿", "safira": "蓝宝石", "safiras": "蓝宝石",
    "coral": "珊瑚", "garnet": "石榴石", "âmbar": "琥珀", "beril": "绿柱石", "tectita": "陨石玻璃",
    "cristal": "水晶", "gema": "宝石", "jóia": "宝石", "pedra": "之石",
    "teia": "蛛网", "natureza": "自然", "elemental": "元素", "elementais": "元素",
    "aeon": "永恒", "anã": "矮人", "anão": "矮人", "anãs": "矮人",
    "conjuradora": "唤灵", "conjuradoras": "唤灵", "conjurador": "唤灵", "conjurado": "唤灵",
    "sombrio": "暗影", "sombria": "暗影", "sombrias": "暗影", "sombra": "暗影", "sombras": "暗影",
    "embutido": "镶金", "embutida": "镶金", "embutidas": "镶金",
    "vampírico": "血族", "vampírica": "血族", "vampíricas": "血族",
    "leonino": "狮心", "leonina": "狮心", "leoninas": "狮心",
    "lupino": "银狼", "lupina": "银狼", "lupinas": "银狼",
    "draconiana": "龙裔", "templário": "圣殿", "templária": "圣殿", "templárias": "圣殿",
    "legionário": "军团", "legionária": "军团", "legionárias": "军团",
    "acolchoado": "厚棉", "acolchoada": "厚棉", "acolchoadas": "厚棉",
    "batido": "鞣革", "cortante": "锋锐", "afiada": "锋利", "pesada": "重型", "leve": "轻型",
    "curto": "短", "curta": "短", "longo": "长", "longa": "长", "larga": "阔", "grande": "巨型",
    "great": "巨型", "duplo": "双刃", "dupla": "双刃", "tripla": "三刃", "curva": "弯", "bastarda": "大",
    "alada": "飞翼", "gótica": "哥特", "romano": "罗马", "oriental": "东方", "medieval": "中世纪", "feudal": "领主",
    "flamejante": "烈焰", "flamejantes": "烈焰", "fogo": "火焰", "gelo": "寒冰", "ice": "寒冰",
    "água": "水", "vento": "疾风", "terra": "大地", "relâmpago": "雷电", "trovão": "雷霆", "thunder": "雷霆", "raios": "雷电",
    "sagrado": "神圣", "sagrada": "神圣", "holy": "神圣", "divino": "神圣", "divina": "神圣", "div": "神圣", "santo": "圣洁",
    "celestial": "天神", "arch": "半神", "mortal": "凡人", "mortais": "凡人", "lendário": "传说", "lendária": "传说", "lend": "传说",
    "arcano": "奥术", "arcana": "奥术", "místico": "秘法", "mística": "秘法", "mágico": "魔法", "mágica": "魔法", "magia": "魔法",
    "misteriosa": "神秘", "secreta": "秘银", "oculto": "隐秘", "invisível": "隐形", "silencioso": "无声",
    "espectral": "幽灵", "espiritual": "灵魂", "alma": "灵魂", "almas": "灵魂", "soul": "灵魂", "espírito": "灵", "espirito": "灵",
    "necromântica": "死灵", "demoníaco": "恶魔", "demoníaca": "恶魔", "infernal": "地狱", "inferno": "炼狱",
    "maldito": "诅咒", "amaldiçoado": "诅咒", "amald": "诅咒", "maligna": "邪恶", "cruel": "残酷",
    "caótico": "混沌", "apocalíptico": "末日", "eterna": "永恒", "eternidade": "永恒", "infinito": "无尽",
    "sangrento": "血腥", "sangrentas": "血腥", "sangue": "鲜血", "sang": "血", "crimson": "猩红",
    "venenosa": "剧毒", "explosiva": "爆裂", "psíquico": "灵能", "mental": "精神",
    "puro": "纯净", "real": "皇家", "nobre": "贵族", "elite": "精英", "superior": "高级", "ultra": "究极",
    "poderoso": "强力", "poderosa": "强力", "bruta": "狂暴", "veloz": "迅捷", "rápido": "极速",
    "destemido": "无畏", "charmoso": "魅力", "elegante": "优雅", "fofinha": "软萌", "raro": "稀有", "rico": "富豪",
    "doméstico": "家养", "selvagem": "野生", "polar": "极地", "anfibio": "两栖", "montês": "山岳", "marinho": "深海",
    "lunar": "月光", "estelar": "星辰", "sol": "太阳", "solaris": "炽日", "luna": "皎月",
    "azul": "蓝色", "azuis": "蓝色", "azure": "蔚蓝", "vermelho": "红色", "vermelha": "红色", "verm": "红色",
    "rubro": "赤红", "rubra": "赤红", "rubras": "赤红", "verde": "绿色", "branco": "白色", "branca": "白色",
    "preto": "黑色", "preta": "黑色", "negro": "暗黑", "negra": "暗黑", "escuridão": "暗黑",
    "roxo": "紫色", "roxa": "紫色", "rosa": "粉色", "amarelo": "黄色", "amarela": "黄色", "marrom": "棕色", "claro": "浅色",
    "pública": "全服", "natalino": "圣诞", "natal": "圣诞", "páscoa": "复活节", "carnaval": "狂欢", "coreano": "韩风",
    "feminino": "女式", "feminina": "女式", "humano": "人类", "militar": "军用", "angelical": "天使",

    # Consumables, scrolls, quests, currencies, misc
    "poção": "药水", "potion": "药水", "elixir": "秘药", "remédio": "药剂", "antídoto": "解毒剂",
    "pílula": "药丸", "pilula": "药丸", "cura": "治疗", "curar": "治愈", "mana": "法力", "hp": "生命", "kappa": "卡帕",
    "saúde": "活力", "vigor": "精力", "força": "力量", "inteligência": "智力", "intelectualidade": "智慧",
    "constituição": "体质", "sabedoria": "智慧", "sagacidade": "睿智", "coragem": "勇气", "justiça": "正义",
    "honra": "荣誉", "honor": "荣誉", "glória": "荣耀", "vitória": "胜利", "victory": "胜利", "triunfo": "凯旋",
    "misericórdia": "慈悲", "amizade": "友谊", "amor": "挚爱", "beleza": "绝美", "originalidade": "独创",
    "imortalidade": "不朽", "ressurreição": "复活", "revelação": "启示", "recuperação": "恢复",
    "proteção": "守护", "defesa": "防御", "ataque": "攻击", "attack": "攻击", "atq": "攻击", "dano": "伤害",
    "crítico": "暴击", "crítica": "暴击", "precisão": "命中", "resistência": "抗性", "resistance": "抗性", "resistente": "坚韧",
    "absorção": "吸收", "bênção": "祝福", "abençoada": "祝福", "perdão": "宽恕", "equilíbrio": "平衡",
    "experiência": "经验", "sorte": "幸运", "chance": "几率", "bônus": "加成", "bonus": "加成",
    "destruição": "毁灭", "derstruição": "毁灭", "corrupção": "堕落", "confusão": "混乱", "tormento": "折磨",
    "fúria": "狂怒", "vingadora": "复仇", "vingador": "复仇", "matadora": "弑杀", "demolidor": "破城",
    "destruidor": "破坏者", "esmagador": "粉碎者", "incapacitador": "致残", "morte": "死亡",
    "pergaminho": "卷轴", "pergamino": "卷轴", "retorno": "回城", "retornar": "返回", "teleporte": "传送",
    "escritura": "契约", "contrato": "契约", "contratual": "契约", "pledge": "誓约",
    "carta": "信函", "bilhete": "票券", "cupom": "兑换券", "coupon": "兑换券", "ticket": "入场券",
    "convite": "邀请函", "ingresso": "门票", "passagem": "通行证", "envelope": "信封", "mandado": "敕令", "exílio": "流放",
    "baú": "宝箱", "caixa": "箱", "box": "宝箱", "bolsa": "背包", "pocket": "口袋", "kit": "礼包",
    "pacote": "礼盒", "conjunto": "套装", "equip": "装备", "item": "物品", "presente": "礼物",
    "chave": "钥匙", "mapa": "地图", "tesouro": "宝藏", "livro": "秘籍", "book": "技能书",
    "barra": "砖", "moeda": "金币", "moedas": "钱币", "dinheiro": "金币", "money": "金币", "cash": "点券", "wyd": "WYD",
    "poeira": "粉末", "pedaço": "碎片", "resto": "残片", "fragmenta": "碎片", "shard": "碎片",
    "âmago": "精魂", "ovo": "蛋", "cria": "幼崽", "criade": "幼崽", "ração": "饲料", "comida": "食物", "sela": "马鞍",
    "amuleto": "护符", "anel": "戒指", "brinco": "耳环", "colar": "项链", "pingente": "吊坠", "ankh": "安卡",
    "medalha": "徽章", "emblema": "纹章", "símbolo": "印记", "simbolo": "印记", "selo": "封印", "seal": "封印", "selado": "封印",
    "marca": "烙印", "capa": "披风", "manto": "斗篷", "esfera": "宝珠", "orb": "法球", "disco": "圆盘",
    "runa": "符文", "runas": "符文", "círculo": "圆环", "círc": "圆环", "cubo": "魔方", "cube": "魔方",
    "tintura": "染料", "removedor": "清除剂", "extração": "萃取", "catalisador": "催化剂",
    "purificador": "净化石", "restaurador": "修复石", "acelerador": "加速器", "stabilizer": "稳定剂",
    "refinado": "精炼", "refinação": "强化", "reforma": "重铸", "composto": "合成", "comp": "合成", "compositor": "合成师",
    "trava": "锁", "destrava": "解锁", "bloqueio": "封锁", "armazenagem": "仓库", "reserva": "储备", "sobresalente": "备用",
    "bandagem": "绷带", "trombeta": "号角", "fruto": "果实", "semente": "种子", "vela": "蜡烛",
    "folha": "叶片", "mandrágora": "曼德拉草", "ervas": "草药", "dente": "利齿", "molar": "臼齿",
    "unha": "利爪", "cabelo": "发丝", "coração": "之心", "olho": "之眼", "olhos": "之眼",
    "cabeça": "头颅", "rosto": "面容", "face": "面具", "asa": "羽翼", "bola": "球", "neve": "冰雪",
    "galho": "枝干", "árvore": "古树", "feijão": "魔豆", "pão": "面包", "salsicha": "香肠",
    "carne": "烤肉", "frango": "烤鸡", "assado": "炙烤", "panqueca": "松饼", "chocolate": "巧克力",
    "marmita": "便当", "bebida": "饮品", "bebidas": "美酒", "perfumada": "芳香", "doce": "糖果",
    "feno": "干草", "cenoura": "胡萝卜", "lágrima": "之泪", "pista": "线索", "cinzas": "灰烬",
    "caveira": "骷髅", "espinhos": "荆棘", "muro": "之墙", "wall": "之墙", "canhão": "火炮",
    "torre": "之塔", "porta": "之门", "portão": "大门", "portal": "传送门", "entrada": "入场券",
    "castelo": "城堡", "castelos": "双城", "cidade": "城镇", "continente": "大陆", "reino": "王国",
    "território": "领地", "vale": "山谷", "escondido": "隐秘", "abismo": "深渊", "caverna": "洞窟",
    "calabouço": "地下城", "dung": "地下城", "subm": "冥界", "pesadelo": "噩梦", "heaven": "天界",
    "guerra": "战争", "war": "战争", "batalha": "战斗", "battle": "战斗", "combate": "战斗", "combatente": "战甲",
    "duelo": "决斗", "caça": "狩猎", "guilda": "公会", "grupo": "队伍", "cidadania": "公民",
    "missão": "任务", "evento": "活动", "leilão": "拍卖", "cassino": "赌场", "serviço": "服务",
    "declaração": "宣战书", "recusa": "停战书", "pedido": "申请书", "chamado": "召唤令", "notif": "公告",
    "nascimento": "诞生", "crescimento": "成长", "growth": "成长", "immaturity": "幼年", "crescente": "新月",
    "troca": "交换", "evocar": "召唤", "evocação": "召唤", "summon": "召唤", "invocação": "召唤",
    "habilidade": "技能", "skill": "技能", "aprendizagem": "专精", "mastery": "精通", "master": "大师",
    "ponto": "点数", "concentração": "专注", "poder": "力量", "power": "之力", "force": "之力",
    "luz": "圣光", "flash": "闪光", "sussurro": "低语", "som": "之音", "visão": "视野", "ilusão": "幻影",
    "imunidade": "免疫", "meditação": "冥想", "alquimia": "炼金", "perícia": "专精", "evasão": "闪避",
    "invisibilidade": "隐身", "metamorfose": "变形", "velocidade": "疾速", "controle": "掌控", "cancelamento": "驱散",
    "enfraquecer": "虚弱", "encantar": "附魔", "agressividade": "狂暴", "ligação": "链接", "conexão": "连结",
    "explosão": "爆破", "etérea": "以太", "etéreas": "以太", "chama": "烈焰", "chamas": "烈焰",
    "nevoa": "迷雾", "nevasca": "暴风雪", "meteoro": "陨石", "tempestade": "风暴", "tempest": "风暴", "windstorm": "狂风",
    "choque": "震击", "julgamento": "审判", "renascimento": "复苏", "desintoxicar": "解毒", "recuperar": "恢复",
    "giro": "旋风", "toque": "之触", "golpe": "打击", "fanatismo": "狂热", "aura": "光环", "vida": "生命", "life": "生命",
    "destino": "命运", "carga": "冲锋", "charge": "冲锋", "assalto": "强袭", "samaritano": "仁慈",
    "noção": "直觉", "perseguição": "追击", "contra": "反击", "counter": "反击", "congelada": "寒冰", "congelamento": "冰冻", "freezing": "冰霜",
    "punhalada": "刺击", "exterminar": "歼灭", "fatal": "致命", "felino": "猎豹", "toxina": "剧毒", "aérea": "空刃",
    "limite": "界限", "mãos": "之手", "espelho": "镜面", "cenote": "圣泉", "absoluta": "绝对",
    "remover": "清除", "memória": "记忆", "anti": "反", "unidade": "统一", "final": "终极",
    "fortalecidos": "强化", "proficiente": "精通", "tiro": "射击", "direto": "直击", "habilidosa": "灵巧",
    "special": "特殊", "another": "异界", "change": "转换", "resi": "抗性", "decrease": "削弱",
    "manaburn": "燃魔", "poworful": "强力", "last": "最后", "plunder": "掠夺", "reinforce": "强化",
    "bleeding": "流血", "ambush": "伏击", "wave": "波纹", "lising": "升腾", "blaze": "烈焰", "luncher": "发射",
    "clod": "寒霜", "fencing": "剑术", "raid": "突袭", "zealot": "狂热者", "peerage": "爵位", "lift": "提升",
    "back": "回归", "ho": "护", "srp": "精良", "wp": "WP", "pvp": "PvP", "toto": "竞猜", "av": "高级",
    "savage": "狂野", "whirlwind": "旋风", "cleave": "顺劈", "crushing": "粉碎", "blow": "重击",
    "bloodlust": "嗜血", "roar": "战吼", "execution": "处决", "strike": "猛击", "seismic": "震地",
    "slam": "猛砸", "cataclysm": "灾厄", "slash": "裂斩", "shield": "盾牌", "bash": "猛击",
    "guard": "守卫", "provoke": "挑衅", "shout": "怒吼", "bulwark": "壁垒", "stance": "姿态",
    "sweep": "横扫", "unbreakable": "不屈", "will": "意志", "fortress": "堡垒", "juggernaut": "巨像",
    "leap": "跃击", "sunder": "破甲", "cry": "呐喊", "rending": "裂空", "frenzy": "狂热",
    "valkyrie": "女武神", "banner": "战旗", "conqueror": "征服者", "wrath": "之怒",
    "vanguard": "先锋", "berserker": "狂战士", "berseker": "狂战士", "warrior": "战士", "wr": "战士",
    "transcendence": "超越", "tk": "圣骑士", "fm": "魔法师", "bm": "驯兽师", "ht": "女猎手",

    # Creatures, mounts, classes, NPCs, proper names
    "transknight": "圣骑士", "trans": "圣骑", "foema": "魔法师", "beastmaster": "驯兽师", "huntress": "女猎手",
    "lobisomem": "狼人", "homem": "人", "astaroth": "阿斯塔罗斯", "titã": "泰坦", "titan": "泰坦", "éden": "伊甸",
    "cavalo": "战马", "horse": "战马", "montaria": "坐骑", "mont": "坐骑", "mount": "坐骑",
    "fantasm": "幽灵", "andaluz": "安达卢西亚", "shire": "夏尔", "thoroughbred": "纯血",
    "unicórnio": "独角兽", "unicornio": "独角兽", "pegasus": "天马", "pégasus": "天马", "unisus": "独角天马",
    "fenrir": "芬里尔", "grifo": "狮鹫", "grifiana": "狮鹫", "hipogrifo": "鹰头马", "klazedale": "克莱兹代尔",
    "svadilfari": "斯瓦迪法利", "sleipnir": "斯莱布尼尔", "gullfaxi": "古尔法西", "tigre": "猛虎",
    "dragão": "巨龙", "draco": "幼龙", "urso": "战熊", "lobo": "巨狼", "javali": "野猪", "porco": "小猪",
    "gorila": "巨猩", "pantera": "黑豹", "serpente": "毒蛇", "aranha": "巨蛛", "tarântula": "毒蛛",
    "escorpião": "巨蝎", "morcego": "蝙蝠", "corvo": "渡鸦", "águia": "雄鹰", "aguia": "雄鹰",
    "condor": "神鹰", "pássaro": "飞鸟", "pomba": "白鸽", "baleia": "巨鲸", "rã": "青蛙", "sapo": "巨蟾",
    "coelho": "灵兔", "galinha": "小鸡", "lagarto": "蜥蜴", "cabra": "山羊", "fera": "魔兽",
    "esqueleto": "骷髅", "zumbi": "僵尸", "troll": "巨魔", "orc": "兽人", "golem": "魔像", "aquagolem": "水魔像",
    "ciclope": "独眼巨人", "minotauro": "牛头人", "taurus": "泰鲁斯", "tauron": "牛头魔", "hidra": "九头蛇",
    "gárgula": "石像鬼", "gorgon": "戈耳工", "lich": "巫妖", "demônio": "恶魔", "demonlord": "魔王",
    "diablo": "迪亚波罗", "balrog": "炎魔", "succubus": "魅魔", "gremlin": "小鬼", "grem": "小鬼",
    "ent": "树人", "treant": "树精", "mantícora": "蝎尾狮", "behemot": "贝希摩斯", "behemoth": "贝希摩斯",
    "verme": "沙虫", "freixo": "灰烬", "imp": "小恶魔", "canibal": "食人魔", "morto": "亡灵", "vivo": "活体",
    "anjo": "天使", "angel": "天使", "fada": "精灵", "fadas": "精灵", "elfo": "精灵", "elfos": "精灵", "élfico": "精灵",
    "dríade": "树灵", "siren": "塞壬", "valquíria": "女武神", "carbunkle": "红宝石兽", "carbuncle": "红宝石兽", "carbun": "红宝石兽",
    "kalintz": "卡林茨", "kefra": "凯夫拉", "zakum": "扎库姆", "amon": "阿蒙", "beriel": "贝里尔", "berial": "贝里尔",
    "lugefer": "卢格菲尔", "talos": "塔洛斯", "argos": "阿耳戈斯", "batorero": "巴托雷罗", "griupan": "格里潘",
    "monge": "武僧", "guerreiro": "勇士", "guerreira": "女战士", "cavaleiro": "骑士", "cav": "骑士", "cavalaria": "骑兵",
    "arqueiro": "弓手", "arq": "弓手", "ranger": "游侠", "mago": "法师", "feiticeiro": "术士", "feiticeira": "女巫",
    "shamã": "萨满", "assassino": "刺客", "assassina": "女刺客", "ferreiro": "铁匠", "comerciante": "商人",
    "artesão": "工匠", "capitão": "队长", "comandante": "指挥官", "chefe": "首领", "vice": "副", "lider": "会长",
    "rei": "王者", "rainha": "女王", "lorde": "领主", "mestre": "大师", "aprendiz": "学徒",
    "guarda": "守卫", "guardião": "守护者", "guardiã": "守护者", "guardiãs": "守护", "soldado": "士兵",
    "lutador": "格斗家", "caçador": "猎人", "caçadora": "女猎手", "herói": "英雄", "campeão": "冠军", "campeões": "冠军",
    "profeta": "先知", "andarilho": "行者", "andarílho": "行者", "aventureiro": "冒险者", "aventureiros": "冒险者",
    "dançarina": "舞娘", "anfitriã": "女主人", "coveiro": "掘墓人", "jardineiro": "园丁", "médico": "医师",
    "batedor": "斥候", "monstro": "怪物", "montro": "怪物", "sábio": "贤者", "ancião": "长老", "amante": "恋人", "amantes": "恋人",

    # Named mythic weapons, runes, gods, places, NPCs
    "armia": "阿米亚", "az": "阿兹兰", "kult": "库尔特", "nipple": "尼弗尔海姆", "kersef": "克塞夫",
    "hekalotia": "海卡洛提亚", "hekalo": "海卡洛提亚", "akelonia": "阿克罗尼亚", "akelo": "阿克罗尼亚",
    "sephira": "神谕", "sephirot": "神谕石", "cythera": "西塞拉", "amunra": "阿蒙拉",
    "odin": "奥丁", "thor": "雷神", "zeus": "宙斯", "hades": "哈迪斯", "athena": "雅典娜", "gaia": "盖亚",
    "hera": "赫拉", "hecate": "赫卡忒", "loki": "洛基", "njord": "尼奥尔德", "vidar": "维达",
    "frigg": "弗丽嘉", "magni": "曼尼", "hella": "海拉", "nerthus": "涅尔图斯", "tyr": "提尔", "týr": "提尔", "hœnir": "海尼尔",
    "æsir": "阿萨神族", "vanaheim": "华纳海姆", "isis": "伊西斯", "hercules": "赫拉克勒斯", "hércules": "赫拉克勒斯",
    "fênix": "凤凰", "midas": "迈达斯", "ramuh": "拉姆", "atilla": "阿提拉", "rudolph": "鲁道夫", "noel": "圣诞老人",
    "gungnir": "冈格尼尔", "mjolnir": "雷神之锤", "gram": "格拉姆", "balmung": "巴尔蒙克", "caliburn": "誓约圣剑",
    "tyrfing": "提尔锋", "gleipnir": "格莱普尼尔", "longinius": "朗基努斯", "vorpal": "斩首", "hrotti": "赫罗蒂",
    "kaumodaki": "神罚锤", "dordje": "金刚杵", "rithil": "瑞希尔", "kenten": "肯滕", "skytalos": "斯凯塔洛斯",
    "khyrius": "凯里乌斯", "hermai": "赫迈", "eirenus": "艾瑞努斯", "neorion": "尼奥里昂", "thrasytes": "斯拉西特",
    "basileus": "巴西琉斯", "pochard": "波查德", "gaoth": "风暴", "eithna": "艾斯娜", "lupercus": "狼神",
    "gae": "魔枪", "bulg": "博尔格", "dianus": "迪亚努斯", "karikas": "卡里卡斯", "svalin": "斯瓦林",
    "nyerdes": "涅尔德斯", "kraika": "克莱卡", "shamir": "沙米尔", "falcon": "猎鹰", "quimerica": "奇美拉",
    "melpômene": "墨尔波墨涅", "potâmides": "河神", "urânia": "乌拉尼亚", "tivas": "蒂瓦斯", "rake": "掠夺者",
    "hophlon": "重装", "sykik": "灵能", "spinner": "旋刃", "shiner": "耀光", "terah": "泰拉", "archie": "阿奇",
    "arnold": "阿诺德", "ruty": "露蒂", "ailyn": "艾琳", "arcadia": "阿卡迪亚", "neil": "尼尔", "tanya": "坦娅",
    "adelas": "阿德拉斯", "caron": "卡戎", "ixio": "伊克西奥", "sophia": "索菲亚", "asder": "阿斯德",
    "elime": "艾利姆", "sylphed": "风灵", "thelion": "塞利昂", "noas": "诺亚斯", "kaizen": "凯森",
    "kapel": "卡佩尔", "acuban": "阿库班", "mencar": "门卡", "birago": "比拉戈", "yus": "尤斯",
    "makav": "马卡夫", "alperath": "阿尔佩拉斯", "qetsiyah": "凯西亚", "helriohdon": "赫利奥顿",
    "berialsuhoja": "贝里尔守护者", "garve": "加夫", "pogobol": "弹跳球", "krill": "磷虾",
    "tteok": "年糕", "tteokguk": "年糕汤", "legend": "传说", "yin": "阴", "yng": "阴", "yang": "阳",
    "netuno": "海王星", "urano": "天王星", "venus": "金星", "marte": "火星", "saturno": "土星", "mercúrio": "水星", "júpiter": "木星",
    # Elder Futhark runes
    "ansuz": "安苏兹", "uraz": "乌鲁兹", "thurisaz": "苏里萨兹", "fehu": "费胡", "raidho": "莱多",
    "kenaz": "肯纳兹", "naudhiz": "诺迪兹", "gebo": "盖博", "wunjo": "温乔", "hagalaz": "哈加拉兹",
    "isa": "伊萨", "jara": "杰拉", "eihwaz": "艾瓦兹", "perthro": "佩尔索", "elhaz": "艾尔哈兹",
    "sowilo": "索维洛", "berkano": "贝尔卡诺", "ehwaz": "埃瓦兹", "tiwaz": "提瓦兹", "mannaz": "曼纳兹",
    "laguz": "拉古兹", "dagaz": "达加兹", "ing": "英古兹", "othel": "奥塞尔",

    # Modifiers, directions, numbers, misc suffixes
    "dias": "天", "hrs": "小时", "lv": "Lv", "nv": "Lv", "le": "精良", "xg": "特大", "mi": "百万", "bi": "十亿",
    "prm": "高级", "ind": "个人", "noname": "未命名", "not": "不可", "used": "使用", "teste": "测试", "premium": "尊享",
    "unidades": "个", "tipo": "型", "classe": "级", "meio": "半", "menor": "小型", "maior": "大型",
    "primeira": "一阶", "segunda": "二阶", "primeiro": "第一", "segundo": "第二", "terceiro": "第三", "quarto": "第四",
    "último": "最终", "última": "最终", "ultima": "最终", "avançada": "高级", "aprimorada": "强化",
    "sul": "南", "leste": "东", "quebrado": "破损", "fogos": "烟花", "artifício": "礼花", "artificio": "礼花",
    "arremesso": "投掷", "corpo": "躯体", "janela": "窗口", "vinha": "藤蔓", "moita": "灌木",
    "boas": "迎新", "big": "特大", "neses": "个月", "temporal": "时空",
    "gigante": "巨型", "assustador": "恐怖", "presas": "獠牙", "cruz": "十字",
    "remanescente": "遗留", "colheita": "收获", "ideal": "理想", "ca": "战马",
    "s/sela": "无鞍", "sela": "马鞍",
    "ii": "II", "iii": "III", "iv": "IV", "vi": "VI", "vii": "VII", "viii": "VIII", "ix": "IX",
}

# Pre-compiled phrase replacements for crisp natural Chinese
PHRASE_REPLACEMENTS: list[tuple[str, str]] = [
    ("Not_Used", "未使用"),
    ("NONAME", "未命名"),
    ("Poeira_de_Lactolerium", "拉克托粉末"),
    ("Poeira_de_Oriharucon", "奥利哈刚粉末"),
    ("Resto_de_Lactolerium", "拉克托碎片"),
    ("Resto_de_Oriharucon", "奥利哈刚碎片"),
    ("Poção_de_Cura", "生命药水"),
    ("Poção_de_Mana", "法力药水"),
    ("Pergaminho_do_Retorno", "回城卷轴"),
    ("Pergaminho_da_Água", "水之卷轴"),
    ("Pergaminho_do_Portal", "传送卷轴"),
    ("Pedra_da_Luz", "光辉之石"),
    ("Pedra_Espiritual", "灵魂石"),
    ("Pedra_Secreta", "秘银之石"),
    ("Pedra_da_Imortalidade", "不朽之石"),
    ("Pedra_do_Sábio", "贤者之石"),
    ("Pedra_Ideal", "理想之石"),
    ("Pedra_Amunra", "阿蒙拉之石"),
    ("Pedra_da_Troca", "交换之石"),
    ("Refinação_Abençoada", "祝福强化石"),
    ("Fogos_de_Artifício", "庆典烟花"),
    ("Fogos_de_Artificio", "庆典烟花"),
    ("Cupom_da_Sorte", "幸运兑换券"),
    ("Cupom_de_Sorte", "幸运兑换券"),
    ("Baú_do_Tesouro", "宝藏箱"),
    ("Mapa_do_Tesouro", "藏宝图"),
    ("Portão_Infernal", "地狱之门"),
    ("Cubo_da_Maldade", "混沌魔方"),
    ("Barra_de_Prata", "银砖"),
    ("Barra_de_Ouro", "金砖"),
    ("Livro_de_Skill_", "技能书·"),
    ("Cria_de_", "幼崽·"),
    ("Ovo_de_", "宠物蛋·"),
    ("Âmago_de_", "精魂·"),
    ("Ração_de_", "饲料·"),
    ("Cavalo_Fantasm", "幽灵战马"),
    ("Cavalo_Andaluz", "安达卢西亚战马"),
    ("Cavalo_de_Fogo", "烈焰战马"),
    ("Gae_Bulg", "魔枪博尔格"),
    ("Frango_Assado", "烤鸡"),
    ("Mão_Sangrenta", "血手印"),
    ("Armadura_de_", "铠甲·"),
    ("Peitoral_de_", "胸甲·"),
    ("Elmo_de_", "头盔·"),
    ("Calça_de_", "护腿·"),
    ("Botas_de_", "战靴·"),
    ("Luvas_de_", "手套·"),
    ("Manoplas_de_", "护手·"),
    ("Espada_de_", "长剑·"),
    ("Arco_de_", "长弓·"),
    ("Lança_de_", "长矛·"),
    ("Machado_de_", "战斧·"),
    ("Martelo_de_", "战锤·"),
    ("Cajado_de_", "法杖·"),
    ("Escudo_de_", "盾牌·"),
]


def _translate_paren_tag(tag: str) -> str:
    """Translate parenthesized suffixes like (E), (30dias), (Anct), (Lv1), (N)."""
    inner = tag[1:-1].strip()
    if not inner:
        return ""
    m = re.fullmatch(r"(\d+)\s*dias?", inner, re.IGNORECASE)
    if m:
        return f"({m.group(1)}天)"
    m = re.fullmatch(r"(\d+)\s*h(?:rs?)?", inner, re.IGNORECASE)
    if m:
        return f"({m.group(1)}小时)"
    m = re.fullmatch(r"(?:lv|nv)\.?(\d+)", inner, re.IGNORECASE)
    if m:
        return f"(Lv{m.group(1)})"
    low = inner.lower()
    simple_tags = {
        "n": "(N)", "m": "(M)", "a": "(A)", "b": "(B)", "c": "(C)",
        "d": "(D)", "e": "(E)", "f": "(F)", "s": "(S)", "p": "(小)",
        "g": "(大)", "le": "(精良)", "xg": "(特大)", "anct": "(远古)",
        "evento": "(活动)", "event": "(活动)", "teste": "(测试)",
        "normal": "(普通)", "místico": "(秘法)", "arcano": "(奥术)",
        "ind": "(个人)", "grupo": "(组队)", "zumbi": "(僵尸)",
        "selado": "(封印)", "prm": "(高级)", "1bi": "(10亿)", "100mi": "(1亿)",
        "50mi": "(5千万)", "10mi": "(1千万)", "5mi": "(500万)", "1mi": "(100万)",
        "24h": "(24小时)", "15d": "(15天)", "30d": "(30天)", "7d": "(7天)",
        "1d": "(1天)", "3d": "(3天)", "hp": "(生命)", "mp": "(法力)",
        "atk": "(攻击)", "atq": "(攻击)", "def": "(防御)", "exp": "(经验)",
    }
    if low in simple_tags:
        return simple_tags[low]
    # Translate inner words recursively (handle "/" and "." separators inside parentheses)
    if "/" in inner:
        parts = [_translate_segment(p.replace(".", " ")) for p in inner.split("/")]
        return f"({'/'.join(parts)})"
    inner_zh = _translate_segment(inner.replace(".", " "))
    return f"({inner_zh})"


def _translate_segment(seg: str) -> str:
    """Translate a core name segment with natural Chinese modifier-before-noun ordering."""
    # Split on underscores/spaces/hyphens while keeping numbers and +N intact
    raw_tokens = [t for t in re.split(r"[_\s]+", seg.strip()) if t]
    if not raw_tokens:
        return ""

    # Separate leading head noun (Portuguese puts noun first: "Elmo de Ferro Anct")
    # vs modifiers ("de Ferro Anct" -> "远古精铁头盔")
    prefix_mods: list[str] = []
    head_nouns: list[str] = []
    other_mods: list[str] = []
    suffix_nums: list[str] = []

    for idx, tok in enumerate(raw_tokens):
        # Preserve pure numbers, +N, LvN, 100mi, 30dias, single tier letters
        if re.fullmatch(r"[+\-]?\d+(?:\.\d+)?%?", tok):
            suffix_nums.append(tok)
            continue
        m_days = re.fullmatch(r"(\d+)dias?", tok, re.IGNORECASE)
        if m_days:
            suffix_nums.append(f"{m_days.group(1)}天")
            continue
        m_hrs = re.fullmatch(r"(\d+)h(?:rs?)?", tok, re.IGNORECASE)
        if m_hrs:
            suffix_nums.append(f"{m_hrs.group(1)}小时")
            continue
        m_mi = re.fullmatch(r"(\d+)mi", tok, re.IGNORECASE)
        if m_mi:
            suffix_nums.append(f"{m_mi.group(1)}百万")
            continue
        m_bi = re.fullmatch(r"(\d+)bi", tok, re.IGNORECASE)
        if m_bi:
            suffix_nums.append(f"{m_bi.group(1)}十亿")
            continue
        m_lv = re.fullmatch(r"(?:lv|nv)(\d+)", tok, re.IGNORECASE)
        if m_lv:
            suffix_nums.append(f"Lv{m_lv.group(1)}")
            continue

        # Handle hyphenated words like Sub-Líder or A-B
        if "-" in tok and len(tok) > 1:
            subparts = [p for p in tok.split("-") if p]
            tr_sub = []
            for sp in subparts:
                sl = sp.lower()
                if sl in STOPWORDS:
                    continue
                tr_sub.append(TOKEN_ZH.get(sl, sp))
            if tr_sub:
                other_mods.append("".join(tr_sub))
            continue

        low = tok.lower().strip(".,:;")
        if not low or low in STOPWORDS:
            continue

        if low in ("anct", "ancient"):
            prefix_mods.append("远古")
            continue
        if low in ("le", "xg"):
            suffix_nums.append(TOKEN_ZH[low])
            continue
        if len(low) == 1 and low.isalpha():
            suffix_nums.append(tok.upper())
            continue

        zh = TOKEN_ZH.get(low)
        if zh is None:
            # Handle numeric prefix/suffix glued to word e.g. "100M", "50K", "LV1"
            m_glued = re.fullmatch(r"([a-zA-ZÀ-ÿ]+)(\d+)", tok)
            if m_glued:
                w_low = m_glued.group(1).lower()
                zh_w = TOKEN_ZH.get(w_low, m_glued.group(1))
                other_mods.append(f"{zh_w}{m_glued.group(2)}")
                continue
            m_glued2 = re.fullmatch(r"(\d+)([a-zA-ZÀ-ÿ]+)", tok)
            if m_glued2:
                w_low = m_glued2.group(2).lower()
                zh_w = TOKEN_ZH.get(w_low, m_glued2.group(2))
                suffix_nums.append(f"{m_glued2.group(1)}{zh_w}")
                continue
            # Fallback: keep original token (unit test will catch any missed words)
            zh = tok

        if idx == 0 and low in HEAD_NOUNS and len(raw_tokens) > 1:
            head_nouns.append(zh)
        else:
            other_mods.append(zh)

    result = "".join(prefix_mods + other_mods + head_nouns + suffix_nums)
    # Clean duplicate consecutive Chinese words (e.g. "头盔头盔")
    result = re.sub(r"([\u4e00-\u9fff]{2,4})\1", r"\1", result)
    return result


def translate_item_name(item_id: int, raw_name: str) -> str:
    """Translate a single item name to crisp Simplified Chinese (<= 61 UTF-8 bytes)."""
    if item_id in EXACT_ITEM_ID_ZH:
        zh = EXACT_ITEM_ID_ZH[item_id]
    else:
        name = raw_name.strip()
        if not name:
            return ""
        # Extract parenthesized / bracketed suffixes first
        paren_tags: list[str] = []

        def _collect_paren(m: re.Match[str]) -> str:
            paren_tags.append(_translate_paren_tag(m.group(0)))
            return " "

        core = re.sub(r"\([^)]*\)|\[[^\]]*\]", _collect_paren, name)

        # Handle special "s/Sela" ("无鞍") and stray trailing ")"
        core = core.replace("s/Sela", "无鞍").replace("S/Sela", "无鞍").replace(")", "")
        core = core.replace("Cav_无鞍", "无鞍战马").replace("Ca_无鞍", "无鞍战马")
        if core.strip() == "Not_Used":
            zh = "未使用"
        else:
            # Handle structured prefixes like "Cria_de_X", "Ovo_de_X", "Âmago_de_X", "Ração_de_X", "Livro_de_Skill_X"
            prefix_handled = None
            for pref, fmt in [
                ("Livro_de_Skill_", "{rest}技能书"),
                ("Cria_de_", "{rest}幼崽"),
                ("Criade_", "{rest}幼崽"),
                ("Ovo_de_", "{rest}蛋"),
                ("Âmago_de_", "{rest}精魂"),
                ("Ração_de_", "{rest}饲料"),
                ("Poção_de_", "{rest}药水"),
                ("Poção_da_", "{rest}药水"),
                ("Pergaminho_do_", "{rest}卷轴"),
                ("Pergaminho_da_", "{rest}卷轴"),
                ("Pergaminho_de_", "{rest}卷轴"),
                ("Pedra_da_", "{rest}之石"),
                ("Pedra_do_", "{rest}之石"),
                ("Pedra_de_", "{rest}之石"),
                ("Poeira_de_", "{rest}粉末"),
                ("Resto_de_", "{rest}碎片"),
                ("Baú_do_", "{rest}宝箱"),
                ("Baú_da_", "{rest}宝箱"),
                ("Baú_de_", "{rest}宝箱"),
                ("Caixa_de_", "{rest}礼盒"),
                ("Caixa_da_", "{rest}礼盒"),
                ("Cupom_de_", "{rest}兑换券"),
                ("Cupom_da_", "{rest}兑换券"),
                ("Cupom_do_", "{rest}兑换券"),
                ("Tintura_", "{rest}染料"),
                ("Barra_de_", "{rest}砖"),
                ("Chave_de_", "{rest}钥匙"),
                ("Chave_da_", "{rest}钥匙"),
                ("Chave_do_", "{rest}钥匙"),
                ("Símbolo_da_", "{rest}印记"),
                ("Símbolo_do_", "{rest}印记"),
                ("Símbolo_de_", "{rest}印记"),
                ("Emblema_da_", "{rest}纹章"),
                ("Emblema_do_", "{rest}纹章"),
                ("Emblema_de_", "{rest}纹章"),
                ("Medalha_da_", "{rest}徽章"),
                ("Medalha_do_", "{rest}徽章"),
                ("Medalha_de_", "{rest}徽章"),
                ("Amuleto_da_", "{rest}护符"),
                ("Amuleto_do_", "{rest}护符"),
                ("Amuleto_de_", "{rest}护符"),
                ("Anel_da_", "{rest}戒指"),
                ("Anel_do_", "{rest}戒指"),
                ("Anel_de_", "{rest}戒指"),
                ("Brinco_da_", "{rest}耳环"),
                ("Brinco_do_", "{rest}耳环"),
                ("Brinco_de_", "{rest}耳环"),
                ("Colar_da_", "{rest}项链"),
                ("Colar_do_", "{rest}项链"),
                ("Colar_de_", "{rest}项链"),
                ("Traje_de_", "{rest}时装"),
                ("Traje_da_", "{rest}时装"),
                ("Traje_do_", "{rest}时装"),
                ("Traje_", "{rest}时装"),
                ("Conjunto_de_", "{rest}套装"),
                ("Conjunto_da_", "{rest}套装"),
                ("Conjunto_do_", "{rest}套装"),
                ("Conjunto_", "{rest}套装"),
                ("Selo_da_", "{rest}封印"),
                ("Selo_do_", "{rest}封印"),
                ("Selo_de_", "{rest}封印"),
                ("Runa_", "{rest}符文"),
            ]:
                if core.startswith(pref):
                    rest = core[len(pref):]
                    rest_zh = _translate_segment(rest)
                    prefix_handled = fmt.format(rest=rest_zh) if rest_zh else fmt.replace("{rest}", "")
                    break

            if prefix_handled is not None:
                zh = prefix_handled
            else:
                zh = _translate_segment(core)

        if paren_tags:
            zh = zh + "".join(t for t in paren_tags if t)

    # Guarantee <= 61 UTF-8 bytes without splitting a multi-byte UTF-8 sequence
    raw_bytes = zh.encode("utf-8")
    if len(raw_bytes) > 61:
        trimmed = zh
        while len(trimmed.encode("utf-8")) > 61:
            trimmed = trimmed[:-1]
        zh = trimmed
    return zh
