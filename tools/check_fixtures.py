"""Check fixture inputs and reference outputs only. Does not run Markpad."""
from pathlib import Path
import json,zipfile,xml.etree.ElementTree as ET
from argparse import ArgumentParser
from subprocess import check_output

parser=ArgumentParser(description=__doc__)
parser.add_argument('--pandoc',action='store_true',help='Check Word and Markdown examples with Pandoc')
opt=parser.parse_args()
root=Path(__file__).resolve().parents[1]/'fixtures'/'1.0.9'
cases=json.loads((root/'manifest.json').read_text(encoding='utf8'))
w='{http://schemas.openxmlformats.org/wordprocessingml/2006/main}'
def require(value,msg):
    if not value:raise ValueError(msg)
def types(p,fmt):
    doc=json.loads(check_output(['pandoc',str(p),'-f',fmt,'-t','json']))
    return [v['t'] for v in doc['blocks']]
require(len(cases)==10 and {x['name'] for x in cases}=={x.stem for x in root.glob('*.docx')},'inventory')
for c in cases:
    n=c['name']
    src=root/(n+'.docx')
    md=root/(n+'.expected.md')
    with zipfile.ZipFile(src) as z:
        require(z.testzip() is None,n)
        for fn in z.namelist():
            if fn.endswith(('.xml','.rels')): ET.fromstring(z.read(fn))
        body=ET.fromstring(z.read('word/document.xml')).find(w+'body')
        tables=body.findall(w+'tbl')
        if n=='image':
            require(z.read('word/media/image1.png')==(root/'diagram.png').read_bytes(),n)
        if n=='style':require(body.find('.//'+w+'color') is not None,n)
        if n=='assumed-header':require(tables[0].find('.//'+w+'tblHeader') is None,n)
        if n in ['horizontal','vertical','nested','multiline','only-complex']:
            t=tables[0]
            if n=='horizontal':require(t.find('.//'+w+'gridSpan').get(w+'val')=='2',n)
            if n in ('vertical','only-complex'):require(t.find('.//'+w+'vMerge') is not None,n)
            if n=='nested':require(t.find('.//'+w+'tbl') is not None,n)
            if n=='multiline':require(any(len(cell.findall(w+'p'))>1 for cell in t.iter(w+'tc')),n)
            require(len(tables)==(1 if n=='only-complex' else 2),n)
    require(md.exists()==(c['status']!='empty'),n)
    if opt.pandoc:require(types(src,'docx'),n)
    if not md.exists():continue
    text=md.read_text(encoding='utf8')
    require(all(x not in text for x in c['excluded']),n)
    if c['codes'] and c['codes'][0] in ('I-TBL-MERGE','I-TBL-NESTED','I-TBL-CONTENT'):
        require(text.index('Начало программы.')<text.index('Конец программы.')<text.index('Экзамен'),n)
    if opt.pandoc:
        blocks=types(md,'gfm')
        if n=='literal':require(blocks==['Header']+['Para']*4,n)
        if len(tables)==2:require(blocks==['Header','Para','Para','Table'],n)
        if n=='basic':require(blocks==['Header','Para','Table'],n)
        if n=='assumed-header':require(blocks==['Header','Table'],n)
require((root/'export.md').exists(),'export')
print('OK: 10 DOCX inputs, 9 Markdown references, 1 export example')
