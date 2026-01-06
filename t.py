def calculate_lru_hit_rate(access_sequence, buffer_size, page_min=1, page_max=50000):
    buffer = set()  
    lru_list = []  
    total = 0
    hit = 0
    for read_write, page_id in access_sequence:
        if page_id < page_min or page_id > page_max:
            continue
        total += 1
        if page_id in buffer:
            lru_list.remove(page_id)
            lru_list.insert(0, page_id)
            hit += 1
        else:
            if len(buffer) >= buffer_size:
                evict_page = lru_list.pop()
                buffer.remove(evict_page)
            buffer.add(page_id)
            lru_list.insert(0, page_id)
    return (hit / total) * 100 if total > 0 else 0

def calculate_clock_hit_rate(access_sequence, buffer_size, page_min=1, page_max=50000):
    buffer = {}
    ref_bits = {}
    hand = 0
    frames = [None] * buffer_size
    total, hit = 0, 0
    for _, page_id in access_sequence:
        if page_id < page_min or page_id > page_max:
            continue
        total += 1
        if page_id in buffer:
            hit += 1
            ref_bits[page_id] = 1
        else:
            while True:
                if frames[hand] is None:
                    break
                elif ref_bits[frames[hand]] == 0:
                    buffer.pop(frames[hand])
                    ref_bits.pop(frames[hand])
                    break
                else:
                    ref_bits[frames[hand]] = 0
                hand = (hand + 1) % buffer_size
            frames[hand] = page_id
            buffer[page_id] = hand
            ref_bits[page_id] = 1
            hand = (hand + 1) % buffer_size
    return (hit / total) * 100 if total > 0 else 0

def calculate_lru2_hit_rate(access_sequence, buffer_size, page_min=1, page_max=50000):
    import collections
    buffer = set()
    last_access = collections.defaultdict(list)
    total, hit = 0, 0
    for idx, (_, page_id) in enumerate(access_sequence):
        if page_id < page_min or page_id > page_max:
            continue
        total += 1
        last_access[page_id].append(idx)
        if page_id in buffer:
            hit += 1
        else:
            if len(buffer) >= buffer_size:
                # 淘汰“第二次访问最早”的页
                lru2 = sorted(buffer, key=lambda pid: last_access[pid][-2] if len(last_access[pid]) >= 2 else -1)
                evict_page = lru2[0]
                buffer.remove(evict_page)
            buffer.add(page_id)
    return (hit / total) * 100 if total > 0 else 0



all_access = []
with open("data-5w-50w-zipf.txt", "r") as f:
    for line in f:
        if not line.strip():
            continue
        parts = line.strip().split(",")
        if len(parts) == 2:
            op = int(parts[0])
            page_id = int(parts[1])
            all_access.append((op, page_id))
hit_rate1 = calculate_lru_hit_rate(all_access, buffer_size=1024)
hit_rate2 = calculate_clock_hit_rate(all_access, buffer_size=1024)
hit_rate3 = calculate_lru2_hit_rate(all_access, buffer_size=1024)
print(f"LRU命中率：{hit_rate1}%")
print(f"CLOCK命中率：{hit_rate2}%") 
print(f"LRU-2命中率：{hit_rate3}%")

# LRU命中率：33.913%
# CLOCK命中率：32.8864%
# LRU-2命中率：42.398599999999995%