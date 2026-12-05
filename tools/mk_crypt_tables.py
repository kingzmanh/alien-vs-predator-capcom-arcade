# One-off: pulls the CPS2 cipher constants (hardware facts) out of the reference
# source into tools/cps2tables.py so the extractor does not need ref/ at run time.
import re,sys
s=open(sys.argv[1]).read()
out=[]
for n in ['fn1_groupA','fn1_groupB','fn2_groupA','fn2_groupB']:
    m=re.search(r'const int %s\[8\] = \{([^}]*)\}'%n,s); out.append('%s=[%s]'%(n,m.group(1).strip()))
for n in ['fn1_r1','fn1_r2','fn1_r3','fn1_r4','fn2_r1','fn2_r2','fn2_r3','fn2_r4']:
    m=re.search(r'const sbox %s_boxes\[4\] =\s*\{(.*?)\n\};'%n,s,re.S)
    body=re.sub(r'//[^\n]*','',m.group(1))
    grp=re.findall(r'\{\s*\{([^}]*)\},\s*\{([^}]*)\},\s*\{([^}]*)\}\s*\}',body,re.S)
    assert len(grp)==4
    out.append('%s=[%s]'%(n,','.join('([%s],[%s],[%s])'%tuple(re.sub(r'\s+','',x).rstrip(',') for x in g) for g in grp)))
for n in ['expand_1st_key','expand_2nd_key','expand_subkey']:
    m=re.search(r'void %s\(.*?static const int bits\[\d+\] =\s*\{(.*?)\};'%n,s,re.S)
    out.append('%s_bits=[%s]'%(n,re.sub(r'\s+','',m.group(1)).rstrip(',')))
open(sys.argv[2],'w').write('# CPS2 cipher constants (from the hardware; algorithm by Andreas Naive, tables via Nicola Salmoria)\n'+'\n'.join(out)+'\n')
