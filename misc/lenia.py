# lowkey atrocious, still refer to the README for run instructions.

import pygame
import random

# Configuration
FPS = 20
grid_size = (180, 100)
block_size = 10
radius = 5

#(alive_state, U0, Ui)
this_gen = [[(0, 0.0, 0.0) for _ in range(grid_size[0])] for _ in range(grid_size[1])]

# Initialize Pygame
pygame.init()
screen_size = tuple(x * block_size for x in grid_size)
screen = pygame.display.set_mode(screen_size)
clock = pygame.time.Clock()

# Precompute shift distances for efficient kernel updates
shift = []
for y in range(radius + 1):
    max_x = 0
    for x in range(radius + 1):
        if y**2 + x**2 < (radius + 1)**2:
            max_x = x
    shift.append(max_x)

# Calculate number of outer kernel cells once
k0_const = 0
for dy in range(-radius, radius + 1):
    for dx in range(-radius, radius + 1):
        if dx**2 + dy**2 < (radius + 1)**2 and not (abs(dx) <= 1 and abs(dy) <= 1):
            k0_const += 1
ki_const = 9  # Inner 3x3 grid minus center
def initialize(this_gen0,density):
    for i in range(len(this_gen0)):
        for t in range(len(this_gen0[0])):
            this_gen0[i][t] = (1,2,2) if (random.randint(0,100) <= density) else (0,2,2)
    return this_gen0

        

def compute_cell(this_gen, y, x):
    if this_gen[y][x][0] == 1:
        rect = pygame.Rect(x * block_size + 1, y * block_size + 1, block_size - 1, block_size - 1)
        pygame.draw.rect(screen, (0, 0, 0), rect)

    k01 = 0
    ki1 = 0
    for dy in range(-radius, radius + 1):
        for dx in range(-radius, radius + 1):
            ny = (y + dy) % grid_size[1]
            nx = (x + dx) % grid_size[0]
            dist_sq = dy**2 + dx**2
            if dist_sq < (radius + 1)**2:
                val = this_gen[ny][nx][0]
                if abs(dx) <= 1 and abs(dy) <= 1:
                    ki1 += val
                else:
                    k01 += val

    U0 = k01 / k0_const
    Ui = ki1 / ki_const

    alive = 1 if ((Ui >= 0.5 and 0.26 <= U0 <= 0.44) or (0.27 <= U0 <= 0.36)) else 0
    return (alive, U0, Ui)


def tick(this_gen):
    next_gen = [[(0, 0.0, 0.0) for _ in range(grid_size[0])] for _ in range(grid_size[1])]
    for y in range(grid_size[1]):
        for x in range(grid_size[0]):
            next_gen[y][x] = compute_cell(this_gen, y, x)
    return next_gen


def display_grid(this_gen):
    for y in range(grid_size[1]):
        for x in range(grid_size[0]):
            if this_gen[y][x][0] == 1:
                rect = pygame.Rect(x * block_size + 1, y * block_size + 1, block_size - 1, block_size - 1)
                pygame.draw.rect(screen, (0, 0, 0), rect)


def display_lines():
    for x in range(1, grid_size[0]):
        pygame.draw.line(screen, (100, 100, 100), (x * block_size, 0), (x * block_size, screen_size[1]))
    for y in range(1, grid_size[1]):
        pygame.draw.line(screen, (100, 100, 100), (0, y * block_size), (screen_size[0], y * block_size))


# Main loop
running = True
pause = False
mouse_cell = (-1, -1)
this_gen = initialize(this_gen, 50)
while running:
    screen.fill((255, 255, 255))

    for event in pygame.event.get():
        if event.type == pygame.QUIT:
            running = False
        elif event.type == pygame.KEYDOWN:
            if event.key == pygame.K_p:
                pause = not pause
                FPS = 15 if pause else 40
            if event.key == pygame.K_r:
                this_gen = initialize(this_gen, 34)

    mouse_buttons = pygame.mouse.get_pressed()
    if any(mouse_buttons):
        mx, my = pygame.mouse.get_pos()
        cx, cy = mx // block_size, my // block_size
        if (cx, cy) != mouse_cell:
            mouse_cell = (cx, cy)
            if pause and 0 <= cx < grid_size[0] and 0 <= cy < grid_size[1]:
                if mouse_buttons[0]:  # Left click to add cell
                    this_gen[cy][cx] = (1, this_gen[cy][cx][1], this_gen[cy][cx][2])
                    this_gen[cy+1][cx+1] = (1, this_gen[cy+1][cx+1][1], this_gen[cy+1][cx+1][2])
                    this_gen[cy+1][cx] = (1, this_gen[cy+1][cx][1], this_gen[cy+1][cx][2])
                    this_gen[cy][cx+1] = (1, this_gen[cy][cx+1][1], this_gen[cy][cx+1][2])
                    this_gen[cy-1][cx+1] = (1, this_gen[cy-1][cx+1][1], this_gen[cy-1][cx+1][2])
                    this_gen[cy-1][cx] = (1, this_gen[cy-1][cx][1], this_gen[cy-1][cx][2])
                    this_gen[cy-1][cx-1] = (1, this_gen[cy-1][cx-1][1], this_gen[cy-1][cx-1][2])
                    this_gen[cy][cx-1] = (1, this_gen[cy][cx-1][1], this_gen[cy][cx-1][2])
                    this_gen[cy+1][cx+1] = (1, this_gen[cy-1][cx+1][1], this_gen[cy-1][cx+1][2])
                elif mouse_buttons[2]:  # Right click to remove cell
                    this_gen[cy][cx] = (0, this_gen[cy][cx][1], this_gen[cy][cx][2])
    else:
        mouse_cell = (-1, -1)

    if not pause:
        this_gen = tick(this_gen)
    else:
        display_grid(this_gen)

    display_lines()
    pygame.display.flip()
    clock.tick(FPS)

pygame.quit()
