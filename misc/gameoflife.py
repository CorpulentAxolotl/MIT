# refer to the README for instructions
# if you read into this code, you may spot the amazing naming habits of a 9th grader

import pygame
import math
FPS = 10
grid_size = (50,50)
block_size = 16

this_gen = [[0 for _ in range(grid_size[0])] for _ in range(grid_size[1])]

pygame.init()

screen_size = tuple(x * block_size for x in grid_size)
my_font = pygame.font.SysFont('Arial', 30)
screen = pygame.display.set_mode(screen_size)
clock = pygame.time.Clock()

#rules:


            
def tick(this_gen0):
    next_gen = [[0 for _ in range(grid_size[0])] for _ in range(grid_size[1])]
    for y in range(len(this_gen0)):
        for x in range(len(this_gen0[0])):
            neigh = 0
            val = this_gen0[y][x]
            if val == 1:
                filled = pygame.Rect(x*block_size+1, y*block_size+1, block_size, block_size)
                pygame.draw.rect(screen, (0,0,0), filled)
            for i in range(y-1,y+2):
                for t in range(x-1,x+2):
                    if (not (i == y and t == x)):
                        neigh += this_gen0[i%grid_size[0]][t%grid_size[1]]
            if this_gen0[y][x]==0:
                if neigh == 3:
                    val = 1
            else:
                if neigh < 2 or neigh > 3:
                    val = 0
            next_gen[y][x] = val
    return next_gen
def display_grid(this_gen0):
    for y in range(len(this_gen0)):
        for x in range(len(this_gen0[0])):
            if this_gen0[y][x] == 1:
                filled = pygame.Rect(x*block_size+1, y*block_size+1, block_size, block_size)
                pygame.draw.rect(screen, (0,0,0), filled)
def display_lines():
    for x in range(1, grid_size[0]):
        for y in range(1, grid_size[1]):
            pygame.draw.line(screen, (100,100,100), (x*block_size,0), (x*block_size,grid_size[0]*block_size))
            pygame.draw.line(screen, (100,100,100), (0,y*block_size), (grid_size[0]*block_size,y*block_size))
running = True
pause = False
mouseDown = False
visCell = (-1,-1)
while running:
    screen.fill((255,255,255))
    for event in pygame.event.get():
        if event.type == pygame.QUIT:
            running = False
        
        if event.type == pygame.KEYDOWN:
            if pygame.key.get_pressed()[pygame.K_p]:
                pause = not pause
            if pygame.key.get_pressed()[pygame.K_r]:
                for i in range(len(this_gen)):
                    for j in range(len(this_gen[0])):
                        this_gen[i][j] = random.choice([0,1,0,0,0,0])
    if pygame.mouse.get_pressed()[0]:
        mouseDown = True
        if pause:
            x, y = pygame.mouse.get_pos()
            y = y//block_size
            x = x//block_size
            if ((x,y) != visCell):
                visCell = (x,y)
                this_gen[y][x] += 1
                this_gen[y][x]%=2
    else:
        mouseDown = False
        visCell = (-1, -1)
    if (not pause):
        this_gen = tick(this_gen)
    else:
        display_grid(this_gen)
    display_lines()
    pygame.display.flip()
    clock.tick(FPS)
pygame.quit()
