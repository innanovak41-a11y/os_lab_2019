#!/usr/bin/env python3
"""
Benchmark S3: сравнение производительности операций PutObject/GetObject/ListObjects
через нативный API (boto3).
"""

import boto3
import time
import os
from datetime import datetime

# Конфигурация
ENDPOINT = os.environ.get('S3_ENDPOINT', 'http://127.0.0.1:4566')
BUCKET = 'lab-bucket'
ACCESS_KEY = os.environ.get('AWS_ACCESS_KEY_ID', 'test')
SECRET_KEY = os.environ.get('AWS_SECRET_ACCESS_KEY', 'test')
REGION = os.environ.get('AWS_DEFAULT_REGION', 'us-east-1')

# Создаём клиент S3
s3 = boto3.client(
    's3',
    endpoint_url=ENDPOINT,
    aws_access_key_id=ACCESS_KEY,
    aws_secret_access_key=SECRET_KEY,
    region_name=REGION
)

def benchmark_put_object(size_bytes, count=10):
    """B1: Загрузка файлов фиксированного размера"""
    data = b'x' * size_bytes
    times = []
    
    for i in range(count):
        key = f'benchmark/put_{size_bytes}_{i}.bin'
        start = time.perf_counter()
        s3.put_object(Bucket=BUCKET, Key=key, Body=data)
        end = time.perf_counter()
        times.append(end - start)
    
    avg = sum(times) / len(times)
    throughput = (size_bytes * count) / sum(times) / 1024 / 1024  # MB/s
    print(f"PutObject {size_bytes}B x{count}: avg={avg:.4f}s, throughput={throughput:.2f} MB/s")
    return avg, throughput

def benchmark_get_object(size_bytes, count=10):
    """B2: Скачивание файлов фиксированного размера"""
    # Сначала загружаем тестовые файлы
    data = b'x' * size_bytes
    for i in range(count):
        key = f'benchmark/get_{size_bytes}_{i}.bin'
        s3.put_object(Bucket=BUCKET, Key=key, Body=data)
    
    times = []
    for i in range(count):
        key = f'benchmark/get_{size_bytes}_{i}.bin'
        start = time.perf_counter()
        s3.get_object(Bucket=BUCKET, Key=key)
        end = time.perf_counter()
        times.append(end - start)
    
    avg = sum(times) / len(times)
    throughput = (size_bytes * count) / sum(times) / 1024 / 1024
    print(f"GetObject {size_bytes}B x{count}: avg={avg:.4f}s, throughput={throughput:.2f} MB/s")
    return avg, throughput

def benchmark_list_objects(count=100):
    """B3: Листинг объектов"""
    # Создаём тестовые объекты
    for i in range(count):
        key = f'benchmark/list_{i}.txt'
        s3.put_object(Bucket=BUCKET, Key=key, Body=b'test')
    
    start = time.perf_counter()
    response = s3.list_objects_v2(Bucket=BUCKET, Prefix='benchmark/list_')
    end = time.perf_counter()
    
    elapsed = end - start
    obj_count = response.get('KeyCount', 0)
    print(f"ListObjects x{count}: elapsed={elapsed:.4f}s, found={obj_count}")
    return elapsed

def cleanup():
    """Удаляем тестовые объекты"""
    response = s3.list_objects_v2(Bucket=BUCKET, Prefix='benchmark/')
    if 'Contents' in response:
        for obj in response['Contents']:
            s3.delete_object(Bucket=BUCKET, Key=obj['Key'])
        print(f"Cleaned up {len(response['Contents'])} objects")

if __name__ == '__main__':
    print(f"=== S3 Benchmark ({datetime.now().isoformat()}) ===")
    print(f"Endpoint: {ENDPOINT}")
    print(f"Bucket: {BUCKET}")
    print()
    
    # B1: PutObject с разными размерами
    print("--- B1: PutObject ---")
    for size in [1024, 10240, 102400, 1048576]:  # 1KB, 10KB, 100KB, 1MB
        benchmark_put_object(size, count=10)
    
    print()
    
    # B2: GetObject с разными размерами
    print("--- B2: GetObject ---")
    for size in [1024, 10240, 102400, 1048576]:
        benchmark_get_object(size, count=10)
    
    print()
    
    # B3: ListObjects
    print("--- B3: ListObjects ---")
    benchmark_list_objects(count=100)
    
    print()
    print("=== Benchmark complete ===")
    
    # Очистка
    cleanup()