"""Build a small dictionary so aliases cannot accidentally pass via another word."""
from pathlib import Path
import sys
sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "Code/PocketMageOS/fold/tools"))
from build_lexicon import encode, spelling_rules

entries = [("chang", "长", 50), ("chang'tuan", "长团", 50), ("pu", "普", 30), ("ou", "欧", 100),
           ("po", "破", 25), ("pu'an", "普安", 100), ("ou'an", "欧安", 200),
           ("yang", "样", 50), ("long", "龙", 50), ("zhong'guo", "中国", 50),
           ("zen'me'yang", "怎么样", 50), ("zen'me'ya", "怎么呀", 20)]
Path(sys.argv[1]).write_bytes(encode(entries, spelling_rules())[0])
