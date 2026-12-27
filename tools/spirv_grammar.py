# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Sirac Ozmen
#
# What each word of a SPIR-V instruction is. Written by
# tools/gen_spirv_grammar.py from the grammar of SPIRV-Headers 1.6, revision 4,
# Copyright 2014-2024 The Khronos Group Inc., whose MIT license is in
# LICENSES/MIT-spirv-headers.txt; do not edit.
# tools/spirv_words.py reads it.

# The opcodes by what follows them: `type` and `result` for the ids of the
# instruction's type and of what it makes, `id` for one it uses, `case` for a
# number as wide as the selector and an id, `value` for a number as wide as its
# type, `operation` for an opcode with its operands. `?` may be left out, `*`
# comes any number of times.
SHAPES = {
    "":
        "0 56 218 219 252 253 255 317 4186 4416 4448 4449 5335 5336 5364 5365 5380",
    "type result":
        "1 41 42 46 48 49 55 299 303 4183 5372 5377 5381 5721 5722 5723 5726 5727 5819",
    "string":
        "2 4 10 330",
    "number number id? string?":
        "3",
    "id string":
        "5 6248",
    "id number string":
        "6",
    "result string":
        "7 11 31 5103 5104 5609",
    "id number number":
        "8",
    "type result id number id*":
        "12 4433",
    "number number":
        "14",
    "number id string id*":
        "15",
    "id ExecutionMode":
        "16 331",
    "number":
        "17 5397",
    "result":
        "19 20 26 34 35 36 37 73 248 322 327 4472 5281 5313 5341 5701 5702 5703 5704 5705 "
        "5706 5707 5708 5709 5710 5711 5712 6199",
    "result number number":
        "21",
    "result number number?":
        "22",
    "result id number":
        "23 24",
    "result id number number number number number number number?":
        "25",
    "result id":
        "27 29 5076 5700",
    "result id id":
        "28 5288 5370",
    "result id*":
        "30 5913",
    "result number id":
        "32",
    "result id id*":
        "33",
    "result number":
        "38 4417 5115 6086",
    "id number":
        "39 247 256 257 6250",
    "type result value":
        "43 50",
    "type result id*":
        "44 51 80 5601 6096 6254",
    "type result number number number":
        "45 323",
    "type result operation":
        "52",
    "type result number id":
        "54",
    "type result id id*":
        "57 65 66 4184 5373 5374 5375 5378 5379 5384 5611",
    "type result number id?":
        "59",
    "type result id id id":
        "60 78 169 202 203 227 232 233 263 283 284 304 318 337 341 345 346 347 348 365 366 "
        "4427 4480 4481 5012 5074 5361 5572 5573 5731 5746 5747 5748 5757 5761 5773 5774 5775"
        " 5786 5788 5804 5806",
    "type result id MemoryAccess?":
        "61",
    "id id MemoryAccess?":
        "62 6221",
    "id id MemoryAccess? MemoryAccess?":
        "63",
    "id id id MemoryAccess? MemoryAccess?":
        "64",
    "type result id id id*":
        "67 70 4419 4420 5369",
    "type result id number":
        "68 123",
    "type result id":
        "69 83 84 100 101 102 104 106 107 109 110 111 112 113 114 115 116 117 118 119 120 121"
        " 122 124 126 127 154 155 156 157 158 159 160 168 200 204 205 207 208 209 210 211 212"
        " 213 214 215 282 300 316 321 324 328 333 400 4421 4422 4428 4429 4430 4447 4460 4461"
        " 4462 4463 4477 4497 4540 4541 5056 5078 5090 5110 5111 5119 5129 5252 5253 5254 "
        "5255 5257 5258 5265 5267 5268 5269 5270 5271 5272 5273 5274 5275 5276 5277 5278 5293"
        " 5296 5307 5308 5320 5322 5323 5324 5325 5326 5327 5328 5329 5330 5331 5332 5333 "
        "5346 5347 5348 5349 5350 5351 5352 5362 5390 5391 5392 5393 5394 5395 5396 5432 5433"
        " 5434 5435 5436 5437 5575 5585 5586 5600 5728 5732 5733 5734 5735 5736 5737 5738 "
        "5739 5740 5741 5742 5743 5744 5745 5752 5754 5765 5766 5767 5768 5769 5777 5778 5779"
        " 5780 5783 5784 5785 5790 5791 5796 5800 5808 5809 5810 5811 5812 5813 5814 5815 "
        "5816 5818 5934 5938 5949 6016 6017 6026 6029 6030 6116 6117 6145 6165 6426 6529 6530"
        " 6531",
    "id Decoration":
        "71 332 5632",
    "id number Decoration":
        "72 5127 5633",
    "id id*":
        "74 6164",
    "id id+number*":
        "75",
    "type result id id":
        "77 86 103 105 128 129 130 131 132 133 134 135 136 137 138 139 140 141 142 143 144 "
        "145 146 147 148 149 150 151 152 161 162 163 164 165 166 167 170 171 172 173 174 175 "
        "176 177 178 179 180 181 182 183 184 185 186 187 188 189 190 191 194 195 196 197 198 "
        "199 261 262 334 335 336 338 339 340 343 344 401 402 403 4166 4432 4479 4542 5011 "
        "5101 5334 5340 5345 5376 5427 5428 5429 5430 5431 5438 5439 5571 5574 5577 5587 5588"
        " 5589 5590 5591 5592 5593 5594 5595 5596 5597 5598 5631 5699 5713 5714 5715 5716 "
        "5717 5718 5719 5720 5725 5729 5730 5750 5753 5755 5756 5770 5771 5772 5776 5795 5797"
        " 5799 5801 5802 5803 5946 5947 6018 6019 6020 6021 6022 6023 6024 6025 6027 6028 "
        "6031 6032 6244",
    "type result id id number*":
        "79 82",
    "type result id number*":
        "81",
    "type result id id ImageOperands?":
        "87 91 95 98 305 309 313 320",
    "type result id id ImageOperands":
        "88 92 306 310",
    "type result id id id ImageOperands?":
        "89 93 96 97 307 311 314 315",
    "type result id id id ImageOperands":
        "90 94 308 312",
    "id id id ImageOperands?":
        "99",
    "type result id id id id":
        "201 229 234 235 236 237 238 239 240 241 242 274 275 278 279 291 295 296 326 5126 "
        "5580 5614 5615 5724 5749 5751 5758 5759 5762 5763 5787 5789 5798 5805 5807 6035 6242",
    "id":
        "220 221 249 254 297 298 4474 4476 5075 5259 5318 5630 5820 6166",
    "id id id":
        "224 260 302 319 329 5291 5578 6142 6143",
    "id id":
        "225 301 4446 4475 5264 5266 5280 5295 5299 5309 5314 5319 5321 5344 5576",
    "id id id id":
        "228 280 281 5304",
    "type result id id id id id id":
        "230 231 259 276 277 5792",
    "type result id+id*":
        "245",
    "id id LoopControl":
        "246",
    "id id id number*":
        "250",
    "id id case*":
        "251",
    "type result id number id":
        "264 265 266 267 268 269 270 271 342 5000 5001 5002 5003 5004 5005 5006 5007 5366 "
        "6401 6402 6403 6404 6405 6406 6407 6408",
    "type result id id id id id":
        "285 286 293 294 325 4482 4483 4500 4501 4502 4503 5300 5301 5382 5760 5764",
    "id id id id id":
        "287 288 5581",
    "type result id id id id id id id id id id id*":
        "292",
    "type result id number id id?":
        "349 350 351 352 353 354 355 356 357 358 359 360 361 362 363 364",
    "type result id id?":
        "4160",
    "type result id?":
        "4161 4162",
    "result id id? id?":
        "4163",
    "type result id id TensorOperands?":
        "4164",
    "id id id TensorOperands?":
        "4165",
    "type result number":
        "4181",
    "id string id*":
        "4182",
    "id id id*":
        "4185",
    "result number id*":
        "4190",
    "type result number id? id?":
        "4418",
    "type result id id id id*":
        "4423 4424",
    "type result id id number":
        "4425",
    "id id id? id? id?":
        "4426",
    "type result id id id id?":
        "4431",
    "type result id id id id id id id MemoryAccess? MemoryAccess?":
        "4434",
    "id id id id id id id id id id id":
        "4445 5337",
    "type result id id number?":
        "4450 4451 4452",
    "type result id id id number?":
        "4453 4454 4455 4459",
    "result id id id id id":
        "4456",
    "type result id id id? MemoryAccess?":
        "4457",
    "id id id id? MemoryAccess?":
        "4458",
    "id id id id id id id id":
        "4473 5306",
    "id id id id id id id id id id id id id id":
        "5249",
    "id id id id id id id id id id id id id":
        "5250 5256 5261 5317",
    "id id id id id id id":
        "5251 5305",
    "id id id id id id id id id id id id":
        "5260 5262 5316 5338 5339",
    "id id id id id id":
        "5263",
    "id id? id?":
        "5279 5315",
    "type result id id id id ImageOperands?":
        "5283",
    "type result id id id id id id id id id id? number?":
        "5289",
    "id id id id id id id?":
        "5290",
    "type result id id id id id id id id id id id id id? number?":
        "5292",
    "id id id id?":
        "5294",
    "type result id id MemoryAccess?":
        "5302",
    "id id id MemoryAccess?":
        "5303",
    "id id id? id?":
        "5310",
    "id id id id id id id id id id id id id? id?":
        "5311",
    "id id id id id id id id id id id id id id? id?":
        "5312",
    "result id id id id":
        "5358",
    "type result id id id MemoryAccess?":
        "5359",
    "id id id id MemoryAccess?":
        "5360",
    "type result id id id MemoryAccess TensorAddressingOperands":
        "5367",
    "id id id MemoryAccess TensorAddressingOperands":
        "5368",
    "result id id id*":
        "5371",
    "type result id id id id number?":
        "5398 6237",
    "type result id id string string":
        "5610",
    "type result id id id id id id id":
        "5781",
    "type result id id id id id id id id":
        "5782 5793",
    "type result id id id id id id id id id id id":
        "5794",
    "type result id number number number number number":
        "5840 5841 5842 5843 5855 5856 5857 5859 5860 5861 5862 5863 5864 5865 5866 5867 5868"
        " 5869 5870 5871 5872 5873 5874 5875 5876 5877 5878 5923 5924 5925 5926 5927 5928 "
        "5929 5930 5931 5932 5933",
    "type result id number id number number number number number":
        "5846 5847 5848 5849 5858 5879 5880 5881 5882",
    "type result id number id number":
        "5850 5851 5852 5853 5854",
    "number*":
        "5887",
    "result id?":
        "5911",
    "result id id?":
        "5912",
    "id*":
        "6090 6091 6092",
    "type result id number number number number":
        "6163",
    "id id id id id id id id id id":
        "6231 6232 6233 6235",
    "id id id id id id id id id":
        "6234",
    "id number id string id*":
        "6249",
    "type result number number*":
        "6251",
    "type result number number number number":
        "6252",
    "type result number*":
        "6253",
    "type result id number id id":
        "6428",
    "id id number id":
        "6429",
}

# The operands that values of an enumeration bring after it. Of a mask, each
# bit that is set brings its own, the lowest first.
MASKS = {
    "ImageOperands": {
        1: "id",
        2: "id",
        4: "id id",
        8: "id",
        16: "id",
        32: "id",
        64: "id",
        128: "id",
        256: "id",
        512: "id",
        65536: "id",
    },
    "LoopControl": {
        8: "number",
        16: "number",
        32: "number",
        64: "number",
        128: "number",
        256: "number",
        65536: "number",
        131072: "number",
        262144: "number",
        524288: "number",
        1048576: "number",
        2097152: "number",
        4194304: "number",
        16777216: "number",
        33554432: "number",
    },
    "MemoryAccess": {
        2: "number",
        8: "id",
        16: "id",
        65536: "id",
        131072: "id",
    },
    "TensorAddressingOperands": {
        1: "id",
        2: "id",
    },
    "TensorOperands": {
        2: "id",
        4: "id",
        8: "id",
    },
}
VALUES = {
    "ExecutionMode": {
        0: "number",
        17: "number number number",
        18: "number number number",
        26: "number",
        30: "number",
        35: "number",
        36: "number",
        37: "id",
        38: "id id id",
        39: "id id id",
        4459: "number",
        4460: "number",
        4461: "number",
        4462: "number",
        4463: "number",
        4490: "number number number",
        5070: "id",
        5071: "id",
        5072: "id id id",
        5073: "id",
        5077: "id id id",
        5102: "id id",
        5270: "number",
        5618: "number",
        5620: "number",
        5621: "number",
        5622: "number",
        5623: "number",
        5893: "number number number",
        5894: "number",
        5896: "number",
        5903: "number",
        6028: "id id",
        6154: "number",
        6160: "number",
        6417: "number",
        6461: "number",
        6462: "id",
        6463: "number",
    },
    "Decoration": {
        1: "number",
        6: "number",
        7: "number",
        11: "number",
        27: "id",
        29: "number",
        30: "number",
        31: "number",
        32: "number",
        33: "number",
        34: "number",
        35: "number",
        36: "number",
        37: "number",
        38: "number",
        39: "number",
        40: "number",
        41: "string number",
        43: "number",
        44: "number",
        45: "number",
        46: "id",
        47: "id",
        5019: "id",
        5020: "id",
        5091: "id",
        5098: "id",
        5100: "id",
        5124: "id",
        5125: "id",
        5256: "number",
        5358: "number",
        5397: "number",
        5599: "number",
        5607: "string",
        5625: "number",
        5628: "number",
        5634: "id",
        5635: "string",
        5636: "string",
        5822: "number number",
        5823: "number number",
        5826: "string",
        5827: "number",
        5828: "number",
        5829: "number",
        5832: "number",
        5834: "string string",
        5835: "number*",
        5836: "number",
        5883: "number",
        5884: "number",
        5900: "number",
        5902: "number",
        5909: "number number",
        5914: "id",
        5915: "id",
        5917: "number",
        5918: "number",
        5919: "number",
        5921: "number",
        5944: "number",
        6080: "number number",
        6170: "number",
        6172: "number",
        6173: "number number number",
        6177: "number",
        6178: "number",
        6179: "number",
        6180: "number",
        6181: "number",
        6182: "number",
        6188: "number string",
        6190: "number",
        6191: "number",
        6247: "id",
        6442: "number number",
        6443: "number number",
    },
}
