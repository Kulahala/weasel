"""Generate an independently learned Rime emoji dictionary from public rime-ice tables."""
from pathlib import Path
from collections import defaultdict
from itertools import product
import sys,re,json
p=Path(sys.argv[1])
em={}
for line in (p/'opencc/emoji.txt').read_text(encoding='utf-8-sig').splitlines():
 if '\t' not in line: continue
 k,v=line.split('\t',1); vs=[s for s in v.split() if s!=k]
 if vs: em[k]=vs
codes=defaultdict(set); chars=defaultdict(list)
for fn in [p/'rime_ice.dict.yaml', *[p/'cn_dicts'/f'{n}.dict.yaml' for n in ['8105','base','ext','shouxin','tencent','others']]]:
 if not fn.exists(): continue
 for line in fn.open(encoding='utf-8-sig'):
  cols=line.strip().split('\t')
  if len(cols)<2 or not re.fullmatch('[A-Za-z]+( [A-Za-z]+)*',cols[1]): continue
  k,c=cols[:2]
  if k in em: codes[k].add(c)
  if len(k)==1 and c not in chars[k] and c.islower(): chars[k].append(c)
exact=len(codes)
for k in em:
 if codes[k]: continue
 # Remaining aliases are ASCII or mixed Latin/Han. Resolve Han using public single-character table.
 tokens=re.findall('[A-Za-z]+|[^A-Za-z\s\W]',k)
 opts=[]
 for token in tokens:
  if token.isascii(): opts.append(list(dict.fromkeys([token.lower(),token])))
  elif token in chars: opts.append(chars[token][:2])
  else: opts=[];break
 if opts:
  for parts in list(product(*opts))[:8]: codes[k].add(' '.join(parts))
missing=[k for k in em if not codes[k]]
assert not missing, ascii(missing)
rows=sorted({(v,c) for k,cs in codes.items() for c in cs for v in em[k]})
header='# Derived from rime-ice public emoji.txt and public dictionaries; retain upstream license.\n---\nname: emoji_dynamic\nversion: "2026-12-22.1"\nsort: by_weight\nuse_preset_vocabulary: false\n...\n# no comment\n'
(p/'emoji_dynamic.dict.yaml').write_text(header+''.join(f'{v}\t{c}\t1\n' for v,c in rows),encoding='utf8')
# Only legacy non-emoji conversions remain in the OpenCC filter.
cfg={'name':'Chinese to non-emoji symbols','segmentation':{'type':'mmseg','dict':{'type':'text','file':'others.txt'}},'conversion_chain':[{'dict':{'type':'text','file':'others.txt'}}]}
(p/'opencc/emoji_dynamic_legacy.json').write_text(json.dumps(cfg,ensure_ascii=False,indent=2),encoding='utf8')

raw_codes=sorted({c.replace(' ','') for v,c in rows})
(p/'lua/emoji_dynamic_codes.lua').write_text('return {\n'+''.join(f'  ["{code}"] = true,\n' for code in raw_codes)+'}\n',encoding='utf8')
print('exact',exact,'resolved',len(em),'rows',len(rows),'raw_codes',len(raw_codes))
