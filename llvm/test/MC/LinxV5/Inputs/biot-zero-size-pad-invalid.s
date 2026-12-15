# CHECK-COUNT-9: error:
B.IOT ->T<0B>
B.IOT mask=0001, last, ->T<0B>
B.IOT T#1, last, ->T<0B>
B.IOT last, ->T<128B>
B.IOT last, ->T<0B>
BSTART.TMOV U32
B.IOT last, ->T<0B>
BSTART.TEPL TADD, U32
B.IOT last, ->T<0B>
BSTART.TMOV DTYPE_NONE
B.DIM zero, 1, ->lb1
B.IOT last, ->T<0B>
BSTART.TMOV DTYPE_NONE
B.IOT last, ->T<0B>
B.DIM zero, 1, ->lb0
