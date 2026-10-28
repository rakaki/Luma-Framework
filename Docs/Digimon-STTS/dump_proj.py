import xml.etree.ElementTree as ET, sys
p = sys.argv[1]
t = ET.parse(p)
r = t.getroot()
ns = ''
for ig in r.iter():
    if ig.tag.endswith('ItemDefinitionGroup'):
        cond = ig.get('Condition', '')
        if 'Development-Release|x64' in cond:
            for child in ig:
                print('###', child.tag.split('}')[-1])
                for kv in child:
                    k = kv.tag.split('}')[-1]
                    v = (kv.text or '').strip()
                    if v:
                        print('   ', k, '=', v[:400])
