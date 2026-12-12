def union(pairs):
    total=0
    end=float('-inf')
    for a,b in sorted(pairs):
        assert b>=a
        total+=max(0,b-max(a,end))
        end=max(end,b)
    return total

def speed(f,k=float('inf')):
    assert 0<=f<=1 and k>=1
    remaining=1-f+f/k
    return 1/remaining if remaining else float('inf')

def check():
    assert union([(5,6),(1,4),(2,3),(0,2),(6,7)])==6
    assert union([])==0 and union([(1,2)]*4)==1
    assert speed(0)==1 and speed(.75)==4 and speed(.5,2)==4/3 and speed(1,10)==10
    assert abs(speed(.99)-100)<1e-10
    for bad in [lambda:union([(2,1)]),lambda:speed(1.2)]:
        try: bad()
        except AssertionError: continue
        raise AssertionError("invalid accounting accepted")
if __name__=='__main__':
    check()
