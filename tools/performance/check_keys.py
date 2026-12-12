"""Independent decoding of the private compact key on Win64."""
import struct
def compare(old,new,hand,draw,discard):
    pos=len(new)-20-8*(hand+draw+discard)
    assert pos>=0
    result=bytearray(new[:pos])
    for n,fmt in [(hand,'<i'),(draw,'<Q'),(discard,'<Q')]:
        assert struct.unpack_from(fmt,new,pos)==(n,)
        result.extend(struct.pack(fmt,n))
        pos+=struct.calcsize(fmt)
        for _ in range(n):
            low,turn,cost,hi=struct.unpack_from('<HBBI',new,pos)
            assert hi<131072
            result.extend(struct.pack('<5i',hi//2,hi%2,cost-128,turn-128,low-32768))
            pos+=8
    assert pos==len(new) and result==old
def self_test():
    old=struct.pack('<i5iQQ',1,65535,1,-128,127,-32768,0,0)
    new=struct.pack('<iHBBIQQ',1,0,255,0,131071,0,0)
    compare(old,new,1,0,0)
    for bit in range(64):
        mutated=bytearray(new)
        mutated[4+bit//8]^=1<<(bit%8)
        try:compare(old,mutated,1,0,0)
        except AssertionError:continue
        raise AssertionError(bit)
