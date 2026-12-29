import sys
root=sys.argv[1]
def patch(path,old,new,count=1):
    p=root+'/'+path; s=open(p).read()
    assert s.count(old)==count,(path,old[:50],s.count(old))
    open(p,'w').write(s.replace(old,new))

patch('qtl/lattice.h',"      ret={{},log()};","      ret=std::tuple<std::vector<splits>,rows>{std::vector<splits>{},log()};")
patch('qtl/lattice.h',"      ret={divs(),{}};","      ret=std::tuple<std::vector<splits>,rows>{divs(),rows{}};")
