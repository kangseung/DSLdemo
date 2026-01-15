def sma(period):
    out = []
    for i in range(0, len(data)):
        if i + 1 < period:
            append(out, 0.0)
        else:
            s = 0.0
            for j in range(i - period + 1, i + 1):
                s = s + data[j]
            append(out, s / period)
    return out

def kdj(period):
    k_list = []
    d_list = []
    j_list = []
    k = 50.0
    d = 50.0
    for i in range(0, len(data)):
        start = i - period + 1
        if start < 0:
            start = 0
        high = data[start]
        low = data[start]
        for j in range(start, i + 1):
            if data[j] > high:
                high = data[j]
            if data[j] < low:
                low = data[j]
        rsv = 0.0
        if high != low:
            rsv = (data[i] - low) * 100.0 / (high - low)
        k = (2.0 / 3.0) * k + (1.0 / 3.0) * rsv
        d = (2.0 / 3.0) * d + (1.0 / 3.0) * k
        jv = 3.0 * k - 2.0 * d
        append(k_list, k)
        append(d_list, d)
        append(j_list, jv)
    return k_list, d_list, j_list
