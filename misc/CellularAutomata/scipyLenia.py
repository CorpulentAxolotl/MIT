# refer to readme for run instructions

import numpy as np
import pygame
from scipy.signal import convolve2d
import random

# Simulation parameters
WIDTH, HEIGHT = 200, 200
RADIUS = 10
MU = 0.14
SIGMA = 0.015
DT = 0.05
block_size = 4

# State and kernel
state = np.zeros((HEIGHT, WIDTH), dtype=np.float32)
cx, cy = WIDTH // 2, HEIGHT // 2
seed = np.random.rand(16, 16)
seed[seed < 0.95] = 0
state[cy - 8:cy + 8, cx - 8:cx + 8] = seed

y, x = np.meshgrid(np.arange(-RADIUS, RADIUS + 1), np.arange(-RADIUS, RADIUS + 1))
r = np.sqrt(x**2 + y**2) / RADIUS
kernel = np.exp(-r**2 * 4)
kernel[r > 1] = 0
kernel /= kernel.sum()

def growth(U):
    return 2 * np.exp(-((U - MU)**2) / (2 * SIGMA**2)) - 1

# Pygame setup
pygame.init()
screen = pygame.display.set_mode((WIDTH * block_size, HEIGHT * block_size))
clock = pygame.time.Clock()
paused = False

running = True
while running:
    for e in pygame.event.get():
        if e.type == pygame.QUIT:
            running = False
        elif e.type == pygame.KEYDOWN and e.key == pygame.K_p:
            paused = not paused
        elif e.type == pygame.KEYDOWN and e.key == pygame.K_r:
            for i in range(WIDTH):
                for j in range (HEIGHT):
                    state[i,j] = random.choice([0,0,0,0,0,0,0,1,0,0,0,0,0])

    # Mouse input (draw while paused)
    if paused:
        my, mx = pygame.mouse.get_pos()
        gx, gy = mx // block_size, my // block_size
        if 0 <= gx < WIDTH and 0 <= gy < HEIGHT:
            if pygame.mouse.get_pressed()[0]:
                state[gy, gx] = 1.0
            elif pygame.mouse.get_pressed()[2]:
                state[gy, gx] = 0.0

    if not paused:
        U = convolve2d(state, kernel, mode='same', boundary='wrap')
        d_state = DT * growth(U)
        state = np.clip(state + d_state, 0, 1)

    # Render
    img = np.stack([state]*3, axis=-1) * 255
    surf = pygame.surfarray.make_surface(img.astype(np.uint8))
    surf = pygame.transform.scale(surf, (WIDTH * block_size, HEIGHT * block_size))
    screen.blit(surf, (0, 0))
    pygame.display.flip()
    clock.tick(60)

pygame.quit()
