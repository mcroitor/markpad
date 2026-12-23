"""Validate sample data only. This script does not invoke Markpad."""
from pathlib import Path
import json
import re
from jsonschema import Draft202012Validator
R=Path(__file__).resolve().parent.parent
def read(p):
    return json.loads((R/p).read_bytes())
def check(ok,where):
    if not ok:
        raise ValueError(where)
def lum(c):
    v=[int(c[i:i+2],16)/255 for i in (1,3,5)]
    return sum(w*(x/12.92 if x<=.04045 else ((x+.055)/1.055)**2.4)
               for w,x in zip([.2126,.7152,.0722],v))
def ratio(a,b):
    return (max(lum(a),lum(b))+.05)/(min(lum(a),lum(b))+.05)
def cases(version):
    base=Path('fixtures')/('1.0.'+str(version))
    data=read(base/'cases.json')
    print(base,len(data))
    return R/base,data
conf=Path('modules/highlights')
alias={}
for kind in ['style','language']:
    schema=read('schemas/'+kind+'.schema.json')
    Draft202012Validator.check_schema(schema)
    val=Draft202012Validator(schema)
    ids=set()
    for p in sorted((R/conf/(kind+'s')).glob('*.json')):
        data=read(p)
        val.validate(data)
        check(data['id'] not in ids,p)
        ids.add(data['id'])
        if kind=='language':
            for a in data['aliases']:
                check(a not in alias,a)
                alias[a]=data['id'] if data['version']==2 else data['lexer']
        else:
            for k,bg in [('light','#ffffff'),('light','#ebebeb'),('dark','#141414'),('dark','#292929'),('print','#ffffff')]:
                check(min(ratio(c,bg) for c in data[k].values())>=4.5,(p,k,bg))
    print(kind,sorted(ids))
guide=(R/'docs/quick-start.md').read_text(encoding='utf8').split('## Code highlighting\n',1)[1]
snippets=re.findall(r'```json\n(.*?)\n```',guide,re.S)
languages=Draft202012Validator(read('schemas/language.schema.json'))
profiles=[json.loads(x) for x in snippets]
check([p['version'] for p in profiles]==[1,2],'quick start language examples')
for profile in profiles:
    languages.validate(profile)
b,h=cases(5)
roles=set(read(conf/'styles/classic.json')['print'])
for c in h:
    s=(b/c['file']).read_text(encoding='utf8').splitlines()
    lang=re.search(r'(?:`{3,}|~{3,})(\S*)',next(x for x in s if '```' in x or '~~~' in x))[1].lower()
    check(alias.get(lang)==c['lexer'],c)
    for q in c['probes']:
        check(q['role'] in roles|{None} and s[q['line']-1].count(q['fragment'])==1,q)

check(len(h)==len({x['file'] for x in h})==18,'cases')
check(set(x['lexer'] for x in h if x['lexer'])=={'cpp','python','bash','php','sql','json','javascript'},'1.0.5 lexer coverage')
check(sum(1 for line in (b/'pages.md').read_text(encoding='utf8').splitlines() if line.startswith('int x'))==160,'pages.md')
print('OK. Verified sample data only. Markpad was not run.')
