"""Validate the supplied fixtures. This does not start Markpad."""
from pathlib import Path
import argparse,json,re,subprocess
root=Path(__file__).resolve().parents[1]
base=root/'fixtures/1.0.11'
parser=argparse.ArgumentParser(description=__doc__)
parser.add_argument('--pandoc',action='store_true',help='compare GFM structures')
parser.add_argument('--schema',type=Path,help='path to Markpad style.schema.json, requires jsonschema')
parser.add_argument('--actual',type=Path,help='directory with <id>.out.md from the application')
args=parser.parse_args()
def require(value,reason):
    if not value:raise ValueError(reason)
def read(path):return json.loads(path.read_text(encoding='utf8'))
def lum(c):
    s=[int(c[i:i+2],16)/255 for i in (1,3,5)]
    a,b,d=[v/12.92 if v<=.04045 else ((v+.055)/1.055)**2.4 for v in s]
    return .2126*a+.7152*b+.0722*d
def ratio(a,b):
    x,y=sorted([lum(a),lum(b)])
    return (y+.05)/(x+.05)
for k,n in [('visual-studio','Visual Studio'),('netbeans','NetBeans')]:
    theme=read(root/'modules/highlights/styles'/(k+'.json'))
    if args.schema:
        import jsonschema
        jsonschema.validate(theme,read(args.schema))
    require(set(theme)==set('version id name light dark print'.split()),k)
    require((theme['version'],theme['id'],theme['name'])==(1,k,n),k)
    for part,bg in [('light','#FFFFFF'),('dark','#1E1E1E'),('print','#FFFFFF')]:
        colors=theme[part]
        require(set(colors)==set('plain keyword type string number comment directive operator identifier'.split()),part)
        require(all(re.fullmatch('#[0-9A-Fa-f]{6}',v) for v in colors.values()),k)
        minimum=min(ratio(bg,v) for v in colors.values())
        print(k,part,round(minimum,2))
        require(minimum>=4.5,k+' '+part)
tables=read(base/'tables.json')
def parse(b):
    return json.loads(subprocess.check_output(['pandoc','-f','gfm','-t','json'],input=b))['blocks']
for case in tables:
    k=case['id']
    src=(base/'tables'/(k+'.in.md')).read_bytes()
    dst=(base/'tables'/(k+'.out.md')).read_bytes()
    require((src!=dst)==case['change'],k)
    require(re.sub(rb'[ \t]',b'',src)==re.sub(rb'[ \t]',b'',dst),k+' content')
    if args.pandoc:
        tree=parse(src)
        require(tree==parse(dst),k+' structure')
        if case['change']:require(any(b['t']=='Table' for b in tree),k)
    if args.actual:require((args.actual/(k+'.out.md')).read_bytes()==dst,k+' actual')
inline=read(base/'inline.json')
for c in inline:
    raw=c['markdown'].encode('utf-16-le')
    for item in c['checks']:
        a,b=item['begin'],item['end']
        require(0<=a<b<=len(raw)//2 and raw[2*a:2*b].decode('utf-16-le')==item['text'],c['id'])
        require(set(item['flags'])<=set('b i link url'.split()),c['id'])
for cases in (tables,inline):require(len(cases)==len({x['id'] for x in cases}),'duplicate')
print('OK:',len(tables),'table pairs,',len(inline),'inline cases,',sum(len(q['checks']) for q in inline),'ranges')
