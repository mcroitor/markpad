"""Check packaged data. Optional Pandoc comparison is independent of Markpad."""
import argparse
import json
import re
import subprocess
from pathlib import Path

BASE = Path(__file__).resolve().parents[1]
DATA = BASE / 'fixtures/1.0.7'

def require(test, error):
    if not test:
        raise ValueError(error)

def read(p):
    return json.loads(p.read_bytes())

def normalized(raw):
    return raw.decode('utf-8-sig').replace('\r\n','\n').replace('\r','\n')

def pandoc(raw):
    cmd=['pandoc','-f','gfm+tex_math_dollars','-t','json']
    return json.loads(subprocess.check_output(cmd,input=normalized(raw).encode(),timeout=20))

def fenced_bytes(raw):
    return re.findall(rb'(?ms)^(?:> | {0,3})(?:```|~~~)[^\n]*\n.*?^(?:> | {0,3})(?:```|~~~)[ \t]*\r?$',raw.replace(b'\r\n',b'\n'))

def main():
    parser=argparse.ArgumentParser()
    parser.add_argument('--pandoc',action='store_true',help='Compare GFM ASTs via installed Pandoc')
    args=parser.parse_args()
    fmt=DATA/'format'
    pairs=read(fmt/'cases.json')
    require(len(pairs)==len({t['input'] for t in pairs})==22,'format count')
    for item in pairs:
        a,b=[(fmt/item[k]).read_bytes() for k in ('input','expected')]
        require((a!=b)==item['changed'],item)
        require(a.startswith(b'\xef\xbb\xbf')==b.startswith(b'\xef\xbb\xbf'),item)
        require(a.endswith((b'\n',b'\r'))==b.endswith((b'\n',b'\r')),item)
        require(re.sub(rb'[ \n\r]',b'',a)==re.sub(rb'[ \n\r]',b'',b),item)
        require(fenced_bytes(a)==fenced_bytes(b),item)
        if item['input']=='protected.in.md':
            def part(s):
                start=s.index(b'```MeRmAiD')
                return s[start:s.index(b'```',start+3)+3]
            require(part(a)==part(b),item)
        if args.pandoc:
            require(pandoc(a)==pandoc(b),('GFM AST mismatch',item))
    print('Formatting:',len(pairs),'pairs including',sum(p['changed'] for p in pairs),'changed')
    if args.pandoc:
        print('Pandoc GFM JSON matches on all pairs. This is not a Markpad semantic check.')
    folder=DATA/'classification'
    items=read(folder/'cases.json')
    require(len(items)==14 and {x['file'] for x in items}=={p.name for p in folder.glob('*.md')}, 'classification')
    for item in items:
        text=normalized((folder/item['file']).read_bytes())
        require(item['eligible']==bool(item['language']=='mermaid' and item['closed'] and item['literal'].strip()),item)
        if args.pandoc and item['kind'] is not None:
            def blocks(tree):
                if isinstance(tree, dict):
                    if tree.get('t')=='CodeBlock':
                        yield tree['c'][1]
                    for v in tree.values():
                        yield from blocks(v)
                if isinstance(tree,list):
                    for v in tree:
                        yield from blocks(v)
            code=list(blocks(pandoc(text.encode())))
            require(len(code)==1 and code[0].rstrip('\n')==item['literal'].rstrip('\n'),item)
    print('Classification:',len(items),'examples')
    folder=DATA/'diagrams'
    diagrams=read(folder/'cases.json')
    require(len(diagrams)==12 and {p.name for p in folder.glob('*.md')}=={x['file'] for x in diagrams},'diagrams')
    for item in diagrams:
        s=normalized((folder/item['file']).read_bytes())
        require(len(item['expected'])==len(re.findall(r'(?m)^(?:> | {0,3})(?:```|~~~)\w',s)),item)
        require(set(item['expected'])<={'code','diagram','error'},item)
    print('Diagram documents:',len(diagrams))
    modes=read(DATA/'modes.json')
    require([x['mode'] for x in modes]==['M','C','P','MC','MP'],'modes')
    for x in modes:
        m=x['mode']
        require((x['source'],x['diagram'],x['previewReadOnly'],x['paged'],x['editable'])==('M' in m,m!='M',len(m)>1,'P' in m,'source' if 'M' in m else 'visual'),x)
    print('View states:',len(modes))
    print('OK. Markpad and Merman were not executed.')
if __name__=='__main__':
    main()
