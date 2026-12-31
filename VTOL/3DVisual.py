import sys
import pygame
import serial

from pygame.locals import DOUBLEBUF, OPENGL
from OpenGL.GL import *
from OpenGL.GLU import *



SERIAL_PORT = "COM7"
BAUD_RATE = 115200

WINDOW_WIDTH = 1000
WINDOW_HEIGHT = 700


try:
    imu_serial = serial.Serial(
        SERIAL_PORT,
        BAUD_RATE,
        timeout=0
    )

except serial.SerialException as error:
    print(f"Could not open {SERIAL_PORT}:")
    print(error)
    print("\nClose Arduino Serial Monitor and check the COM port.")
    sys.exit(1)


def draw_box(length, height, width, color):
    """Draw a rectangular box centered on the origin."""

    x = length / 2
    y = width / 2
    z = height / 2

    vertices = (
        ( x,  y,  z),
        ( x, -y,  z),
        (-x, -y,  z),
        (-x,  y,  z),
        ( x,  y, -z),
        ( x, -y, -z),
        (-x, -y, -z),
        (-x,  y, -z),
    )

    faces = (
        (0, 1, 2, 3),
        (4, 7, 6, 5),
        (0, 4, 5, 1),
        (1, 5, 6, 2),
        (2, 6, 7, 3),
        (4, 0, 3, 7),
    )

    edges = (
        (0, 1), (1, 2), (2, 3), (3, 0),
        (4, 5), (5, 6), (6, 7), (7, 4),
        (0, 4), (1, 5), (2, 6), (3, 7),
    )

    glColor3f(*color)

    glBegin(GL_QUADS)

    for face in faces:
        for vertex_index in face:
            glVertex3fv(vertices[vertex_index])

    glEnd()

    glColor3f(0.08, 0.08, 0.08)
    glLineWidth(1.5)

    glBegin(GL_LINES)

    for edge in edges:
        glVertex3fv(vertices[edge[0]])
        glVertex3fv(vertices[edge[1]])

    glEnd()


def draw_aircraft():

    # fuselage: points along body X axis
    draw_box(
        length=4.8,
        height=0.45,
        width=0.75,
        color=(0.15, 0.65, 0.95)
    )

    # main wing: wide along body Y axis
    draw_box(
        length=1.1,
        height=0.16,
        width=6.2,
        color=(0.95, 0.45, 0.12)
    )

    # tail elevator
    glPushMatrix()
    glTranslatef(-1.9, 0.0, 0.15)

    draw_box(
        length=0.7,
        height=0.12,
        width=2.4,
        color=(0.95, 0.75, 0.15)
    )

    glPopMatrix()

    # tail rudder
    glPushMatrix()
    glTranslatef(-1.9, 0.0, 0.55)

    draw_box(
        length=0.75,
        height=1.1,
        width=0.12,
        color=(0.85, 0.2, 0.2)
    )

    glPopMatrix()

    # nose
    glColor3f(1.0, 0.15, 0.15)
    glBegin(GL_TRIANGLES)

    glVertex3f(2.8, 0.0, 0.0)
    glVertex3f(2.35, 0.35, 0.25)
    glVertex3f(2.35, -0.35, 0.25)

    glVertex3f(2.8, 0.0, 0.0)
    glVertex3f(2.35, -0.35, -0.25)
    glVertex3f(2.35, 0.35, -0.25)

    glEnd()


def draw_world_axes():

    glLineWidth(3.0)
    glBegin(GL_LINES)

    # X axis: red
    glColor3f(1.0, 0.1, 0.1)
    glVertex3f(0, 0, 0)
    glVertex3f(3, 0, 0)

    # Y axis: green
    glColor3f(0.1, 1.0, 0.1)
    glVertex3f(0, 0, 0)
    glVertex3f(0, 3, 0)

    # Z axis: blue
    glColor3f(0.1, 0.3, 1.0)
    glVertex3f(0, 0, 0)
    glVertex3f(0, 0, 3)

    glEnd()


def draw_grid():
    """Draw a stationary horizontal reference grid."""

    glColor3f(0.28, 0.28, 0.32)
    glLineWidth(1.0)

    glBegin(GL_LINES)

    for value in range(-10, 11):
        glVertex3f(value, -10, -2)
        glVertex3f(value, 10, -2)

        glVertex3f(-10, value, -2)
        glVertex3f(10, value, -2)

    glEnd()


# --------------------------------------------------
# Serial parsing
# --------------------------------------------------

def read_latest_orientation(current_orientation):
    """
    Read every currently available line and retain only the newest
    complete orientation sample.
    """

    latest = current_orientation

    while imu_serial.in_waiting:
        try:
            line = imu_serial.readline().decode(
                "utf-8",
                errors="ignore"
            ).strip()

            parts = line.split(",")

            if len(parts) != 3:
                continue

            roll = float(parts[0])
            pitch = float(parts[1])
            yaw = float(parts[2])

            latest = (roll, pitch, yaw)

        except ValueError:
            # Ignore initialization messages or incomplete lines
            continue

    return latest


pygame.init()

font = pygame.font.SysFont("arial", 24)

pygame.display.set_mode(
    (WINDOW_WIDTH, WINDOW_HEIGHT),
    DOUBLEBUF | OPENGL
)

pygame.display.set_caption("VTOL IMU Orientation")

glEnable(GL_DEPTH_TEST)
glEnable(GL_MULTISAMPLE)

glClearColor(0.06, 0.065, 0.08, 1.0)

glMatrixMode(GL_PROJECTION)
glLoadIdentity()

gluPerspective(
    45.0,
    WINDOW_WIDTH / WINDOW_HEIGHT,
    0.1,
    100.0
)

glMatrixMode(GL_MODELVIEW)

def draw_text(text, x, y, font, text_color=(255, 255, 255)):

    text_surface = font.render(
        text,
        True,
        text_color
    )

    text_data = pygame.image.tostring(
        text_surface,
        "RGBA",
        True
    )

    width = text_surface.get_width()
    height = text_surface.get_height()

    glEnable(GL_BLEND)
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA)

    glDisable(GL_DEPTH_TEST)

    glWindowPos2d(
        x,
        WINDOW_HEIGHT - y - height
    )

    glDrawPixels(
        width,
        height,
        GL_RGBA,
        GL_UNSIGNED_BYTE,
        text_data
    )

    glEnable(GL_DEPTH_TEST)
    glDisable(GL_BLEND)

clock = pygame.time.Clock()

roll = 0.0
pitch = 0.0
yaw = 0.0

running = True
while running:

    for event in pygame.event.get():
        if event.type == pygame.QUIT:
            running = False

        elif event.type == pygame.KEYDOWN:
            if event.key == pygame.K_ESCAPE:
                running = False

    roll, pitch, yaw = read_latest_orientation(
        (roll, pitch, yaw)
    )

    pygame.display.set_caption(
        f"VTOL IMU — "
        f"Roll {roll:7.2f}° | "
        f"Pitch {pitch:7.2f}° | "
        f"Yaw {yaw:7.2f}°"
    )

    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT)

    glLoadIdentity()

    # Camera position
    gluLookAt(
        10, -12, 8,   # Camera position
        0, 0, 0,      # Look-at point
        0, 0, 1       # World-up direction
    )

    # Stationary world references
    draw_grid()
    draw_world_axes()

    # Save the stationary coordinate system
    glPushMatrix()

    """
      Apply rotations in aircraft/body orientation.

      Because OpenGL applies these in reverse mathematical order,
      these calls represent approximately:

          R = Rz(yaw) * Ry(pitch) * Rx(roll)
    """

    glRotatef(yaw,   0, 0, 1)
    glRotatef(pitch, 0, 1, 0)
    glRotatef(roll,  1, 0, 0)

    draw_aircraft()

    glPopMatrix()

    draw_text(
        f"Roll:  {roll:8.2f}°",
        15,
        15,
        font
    )

    draw_text(
        f"Pitch: {pitch:8.2f}°",
        15,
        45,
        font
    )

    draw_text(
        f"Yaw:   {yaw:8.2f}°",
        15,
        75,
        font
    )

    pygame.display.flip()
    clock.tick(120)





imu_serial.close()
pygame.quit()
