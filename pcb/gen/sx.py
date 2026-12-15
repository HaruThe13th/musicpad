# Minimal S-expression parser/printer for KiCad files
import re
TOK=re.compile(r'\s*(?:(\()|(\))|("(?:[^"\\]|\\.)*")|([^\s()"]+))')
class Sym(str): pass
def parse(s):
    pos=0; stack=[[]]
    while True:
        m=TOK.match(s,pos)
        if not m or m.end()==pos: break
        pos=m.end()
        if m.group(1): stack.append([])
        elif m.group(2):
            l=stack.pop(); stack[-1].append(l)
        elif m.group(3): stack[-1].append(m.group(3)[1:-1].replace('\\"','"').replace('\\\\','\\'))
        else: stack[-1].append(Sym(m.group(4)))
    return stack[0][0]
def q(x):
    if isinstance(x,Sym): return str(x)
    if isinstance(x,bool): return 'yes' if x else 'no'
    if isinstance(x,(int,float)):
        if isinstance(x,float): 
            r=f'{x:.4f}'.rstrip('0').rstrip('.'); return r if r not in('-0','') else '0'
        return str(x)
    return '"'+str(x).replace('\\','\\\\').replace('"','\\"').replace('\n','\\n')+'"'
def dump(e,ind=0):
    if not isinstance(e,list): return q(e)
    simple=all(not isinstance(x,list) for x in e)
    if simple: return '('+' '.join(q(x) for x in e)+')'
    out='('+' '.join(q(x) for x in e if not isinstance(x,list))
    # keep order: heads first then lists in order (we assume atoms come first)
    parts=[]; 
    head=[];rest=[]
    seen_list=False
    for x in e:
        if isinstance(x,list): seen_list=True; rest.append(x)
        elif not seen_list: head.append(x)
        else: rest.append(x)
    out='('+' '.join(q(x) for x in head)
    for x in rest:
        out+='\n'+'\t'*(ind+1)+dump(x,ind+1)
    return out+'\n'+'\t'*ind+')'
def find(e,name): return [x for x in e if isinstance(x,list) and x and x[0]==name]
def find1(e,name):
    r=find(e,name); return r[0] if r else None
