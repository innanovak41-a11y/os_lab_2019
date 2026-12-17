#!/usr/bin/env python3
"""
Построение графиков результатов бенчмарка S3.
"""

import matplotlib.pyplot as plt
import numpy as np

# Данные из бенчмарка
sizes_kb = [1, 10, 100, 1024]  # KB
sizes_labels = ['1 KB', '10 KB', '100 KB', '1 MB']

put_throughput = [0.10, 1.05, 17.73, 93.07]  # MB/s
get_throughput = [0.24, 2.46, 26.40, 237.64]  # MB/s

put_time = [0.0093, 0.0093, 0.0055, 0.0107]  # seconds
get_time = [0.0040, 0.0040, 0.0037, 0.0042]  # seconds

# График 1: Throughput vs Size
fig, (ax1, ax2) = plt.subplots(1, 2, figsize=(14, 5))

ax1.plot(sizes_kb, put_throughput, 'bo-', linewidth=2, markersize=8, label='PutObject')
ax1.plot(sizes_kb, get_throughput, 'rs-', linewidth=2, markersize=8, label='GetObject')
ax1.set_xscale('log')
ax1.set_yscale('log')
ax1.set_xlabel('Размер файла (KB)', fontsize=12)
ax1.set_ylabel('Throughput (MB/s)', fontsize=12)
ax1.set_title('Пропускная способность S3 операций', fontsize=14, fontweight='bold')
ax1.legend(fontsize=11)
ax1.grid(True, alpha=0.3)
ax1.set_xticks(sizes_kb)
ax1.set_xticklabels(sizes_labels)

# График 2: Время операции vs Size
ax2.plot(sizes_kb, put_time, 'bo-', linewidth=2, markersize=8, label='PutObject')
ax2.plot(sizes_kb, get_time, 'rs-', linewidth=2, markersize=8, label='GetObject')
ax2.set_xscale('log')
ax2.set_xlabel('Размер файла (KB)', fontsize=12)
ax2.set_ylabel('Время операции (секунды)', fontsize=12)
ax2.set_title('Время выполнения S3 операций', fontsize=14, fontweight='bold')
ax2.legend(fontsize=11)
ax2.grid(True, alpha=0.3)
ax2.set_xticks(sizes_kb)
ax2.set_xticklabels(sizes_labels)

plt.tight_layout()
plt.savefig('/tmp/s3_benchmark_results.png', dpi=150, bbox_inches='tight')
print("График сохранён: /tmp/s3_benchmark_results.png")
plt.show()

# Таблица результатов
print("\n" + "="*70)
print("СВОДНАЯ ТАБЛИЦА РЕЗУЛЬТАТОВ БЕНЧМАРКА S3")
print("="*70)
print(f"{'Операция':<15} {'Размер':<10} {'Время (s)':<12} {'Throughput (MB/s)':<18}")
print("-"*70)
for i, size in enumerate(sizes_labels):
    print(f"{'PutObject':<15} {size:<10} {put_time[i]:<12.4f} {put_throughput[i]:<18.2f}")
for i, size in enumerate(sizes_labels):
    print(f"{'GetObject':<15} {size:<10} {get_time[i]:<12.4f} {get_throughput[i]:<18.2f}")
print("="*70)
print(f"\nListObjects (100 объектов): 0.0374 секунды")
print("="*70)